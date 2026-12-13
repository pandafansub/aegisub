// Copyright (c) 2006-2007, Rodrigo Braz Monteiro, Evgeniy Stepanov
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//   * Redistributions of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//   * Neither the name of the Aegisub Group nor the names of its contributors
//     may be used to endorse or promote products derived from this software
//     without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

/// @file subtitles_provider_libass.cpp
/// @brief libass-based subtitle renderer
/// @ingroup subtitle_rendering
///

#include "subtitles_provider_libass.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_info.h"
#include "ass_style.h"
#include "compat.h"
#include "include/aegisub/subtitles_provider.h"
#include "video_frame.h"

#include <libaegisub/background_runner.h>
#include <libaegisub/dispatch.h>
#include <libaegisub/exception.h>
#include <libaegisub/log.h>
#include <libaegisub/make_unique.h>
#include <libaegisub/util.h>

#include <algorithm>
#include <atomic>
#include <boost/gil.hpp>
#include <climits>
#include <cmath>
#include <memory>
#include <mutex>

#include <wx/intl.h>
#include <wx/thread.h>

extern "C" {
#include <ass/ass.h>
}

namespace {
/// Created on first use, after agi::dispatch::Init, so that it is destroyed
/// before the thread pool it runs on
agi::dispatch::Queue& CacheQueue() {
	static auto queue = agi::dispatch::Create();
	return *queue;
}
ASS_Library *library;

void msg_callback(int level, const char *fmt, va_list args, void *) {
	if (level >= 7) return;
	char buf[1024];
#ifdef _WIN32
	vsprintf_s(buf, sizeof(buf), fmt, args);
#else
	vsnprintf(buf, sizeof(buf), fmt, args);
#endif

	if (level < 2) // warning/error
		LOG_I("subtitle/provider/libass") << buf;
	else // verbose
		LOG_D("subtitle/provider/libass") << buf;
}

ASS_Renderer *NewRenderer() {
	auto renderer = ass_renderer_init(library);
	if (renderer) {
		ass_set_font_scale(renderer, 1.);
		ass_set_fonts(renderer, nullptr, "Sans", 1, nullptr, true);
	}
	return renderer;
}

// Stuff used on the cache thread, owned by a shared_ptr in case the provider
// gets deleted before the cache finishing updating
struct cache_thread_shared {
	ASS_Renderer *renderer = nullptr;
	std::atomic<bool> ready{false};
	~cache_thread_shared() { if (renderer) ass_renderer_done(renderer); }
};

class LibassSubtitlesProvider final : public SubtitlesProvider {
	agi::BackgroundRunner *br;
	std::shared_ptr<cache_thread_shared> shared;
	ASS_Track* ass_track = nullptr;

	/// Renderer of the overlay, kept apart so that drawing at the video's
	/// resolution (screenshots) does not throw away its caches, which are
	/// tied to the frame size
	ASS_Renderer *overlay_renderer = nullptr;
	/// Geometry overlay_renderer is set up for
	SubtitlesOverlayGeometry overlay_geometry;

	ASS_Renderer *renderer() {
		if (shared->ready)
			return shared->renderer;

		auto block = [&] {
			if (shared->ready)
				return;
			agi::util::sleep_for(250);
			if (shared->ready)
				return;
			br->Run([=](agi::ProgressSink *ps) {
				ps->SetTitle(from_wx(_("Updating font index")));
				ps->SetMessage(from_wx(_("This may take several minutes")));
				ps->SetIndeterminate();
				while (!shared->ready && !ps->IsCancelled())
					agi::util::sleep_for(250);
			});
		};

		if (wxThread::IsMain())
			block();
		else
			agi::dispatch::Main().Sync(block);
		return shared->renderer;
	}

public:
	LibassSubtitlesProvider(agi::BackgroundRunner *br);
	~LibassSubtitlesProvider();

	void LoadSubtitles(const char *data, size_t len) override {
		if (ass_track) ass_free_track(ass_track);
		ass_track = ass_read_memory(library, const_cast<char *>(data), len, nullptr);
		if (!ass_track) throw agi::InternalError("libass failed to load subtitles.");
	}

	void DrawSubtitles(VideoFrame &dst, double time) override;

	bool SupportsOverlay() const override { return true; }
	bool DrawOverlay(double time, SubtitlesOverlayGeometry const& geometry, bool force, SubtitlesOverlay &out) override;

	void Reinitialize() override {
		// No need to reinit if we're not even done with the initial init
		if (!shared->ready)
			return;

		ass_renderer_done(shared->renderer);
		shared->renderer = NewRenderer();

		if (overlay_renderer) {
			ass_renderer_done(overlay_renderer);
			overlay_renderer = nullptr;
		}
	}
};

LibassSubtitlesProvider::LibassSubtitlesProvider(agi::BackgroundRunner *br)
: br(br)
, shared(std::make_shared<cache_thread_shared>())
{
	auto state = shared;
	CacheQueue().Async([state] {
		state->renderer = NewRenderer();
		state->ready = true;
	});
}

LibassSubtitlesProvider::~LibassSubtitlesProvider() {
	if (overlay_renderer) ass_renderer_done(overlay_renderer);
	if (ass_track) ass_free_track(ass_track);
}

#define _r(c) ((c)>>24)
#define _g(c) (((c)>>16)&0xFF)
#define _b(c) (((c)>>8)&0xFF)
#define _a(c) ((c)&0xFF)

void LibassSubtitlesProvider::DrawSubtitles(VideoFrame &frame,double time) {
	ass_set_frame_size(renderer(), frame.width, frame.height);
	// Draws at the video's own resolution (storage res); DrawOverlay is the
	// one that draws at the display's
	ass_set_storage_size(renderer(), frame.width, frame.height);

	ASS_Image* img = ass_render_frame(renderer(), ass_track, int(time * 1000), nullptr);

	// libass actually returns several alpha-masked monochrome images.
	// Here, we loop through their linked list, get the colour of the current, and blend into the frame.
	// This is repeated for all of them.

	using namespace boost::gil;
	auto dst = interleaved_view(frame.width, frame.height, (bgra8_pixel_t*)frame.data.data(), frame.width * 4);
	if (frame.flipped)
		dst = flipped_up_down_view(dst);

	for (; img; img = img->next) {
		unsigned int opacity = 255 - ((unsigned int)_a(img->color));
		unsigned int r = (unsigned int)_r(img->color);
		unsigned int g = (unsigned int)_g(img->color);
		unsigned int b = (unsigned int)_b(img->color);

		auto srcview = interleaved_view(img->w, img->h, (gray8_pixel_t*)img->bitmap, img->stride);
		auto dstview = subimage_view(dst, img->dst_x, img->dst_y, img->w, img->h);

		transform_pixels(dstview, srcview, dstview, [=](const bgra8_pixel_t frame, const gray8_pixel_t src) -> bgra8_pixel_t {
			unsigned int k = ((unsigned)src) * opacity / 255;
			unsigned int ck = 255 - k;

			bgra8_pixel_t ret;
			ret[0] = (k * b + ck * frame[0]) / 255;
			ret[1] = (k * g + ck * frame[1]) / 255;
			ret[2] = (k * r + ck * frame[2]) / 255;
			ret[3] = 0;
			return ret;
		});
	}
}

/// Largest scale of the video at which the overlay is drawn. Past it the
/// overlay is drawn at this scale and stretched by the display, as glyphs and
/// blurs grow with the square of the scale and most of them are off screen.
constexpr double max_overlay_scale = 4.;

/// x / 255, rounded, for x in [0, 255 * 255]
inline unsigned div255(unsigned x) {
	x += 128;
	return (x + (x >> 8)) >> 8;
}

bool LibassSubtitlesProvider::DrawOverlay(double time, SubtitlesOverlayGeometry const& requested, bool force, SubtitlesOverlay &out) {
	if (!ass_track || !requested.IsValid()) return false;

	// Past max_overlay_scale, draw a scaled down version of the whole area
	SubtitlesOverlayGeometry geometry = requested;
	double scale = std::max(double(requested.video_w) / requested.storage_w,
	                        double(requested.video_h) / requested.storage_h);
	if (scale > max_overlay_scale) {
		double s = max_overlay_scale / scale;
		auto scaled = [=](int v) { return int(std::lround(v * s)); };
		geometry.width = std::max(1, scaled(requested.width));
		geometry.height = std::max(1, scaled(requested.height));
		geometry.video_x = scaled(requested.video_x);
		geometry.video_y = scaled(requested.video_y);
		geometry.video_w = std::max(1, scaled(requested.video_w));
		geometry.video_h = std::max(1, scaled(requested.video_h));
	}

	if (!overlay_renderer) {
		renderer(); // waits for the font cache
		overlay_renderer = NewRenderer();
		if (!overlay_renderer) return false;
		overlay_geometry = SubtitlesOverlayGeometry();
	}

	if (geometry != overlay_geometry) {
		// The video rectangle inside the frame, as margins: negative where the
		// video goes past the visible area. With use_margins off, libass places
		// the subtitles in the video rectangle and only crops them to the frame.
		ass_set_frame_size(overlay_renderer, geometry.width, geometry.height);
		ass_set_storage_size(overlay_renderer, geometry.storage_w, geometry.storage_h);
		ass_set_margins(overlay_renderer,
			geometry.video_y,
			geometry.height - geometry.video_y - geometry.video_h,
			geometry.video_x,
			geometry.width - geometry.video_x - geometry.video_w);
		ass_set_use_margins(overlay_renderer, 0);
		// The pixel aspect is left to libass, which works it out from the
		// video rectangle and the storage size: with a forced aspect ratio
		// the subtitles are stretched with the video, as when drawn on it
		overlay_geometry = geometry;
		force = true;
	}

	int changed = 0;
	ASS_Image *images = ass_render_frame(overlay_renderer, ass_track, int(time * 1000), &changed);
	if (!changed && !force) return false;

	auto visible = [](ASS_Image const* img) {
		return img->w > 0 && img->h > 0 && _a(img->color) != 0xFF;
	};

	int left = INT_MAX, top = INT_MAX, right = INT_MIN, bottom = INT_MIN;
	for (auto img = images; img; img = img->next) {
		if (!visible(img)) continue;
		left = std::min(left, img->dst_x);
		top = std::min(top, img->dst_y);
		right = std::max(right, img->dst_x + img->w);
		bottom = std::max(bottom, img->dst_y + img->h);
	}

	out.geometry = geometry;
	if (left >= right) {
		out.x = out.y = out.w = out.h = 0;
		out.data.clear();
		return true;
	}

	out.x = left;
	out.y = top;
	out.w = right - left;
	out.h = bottom - top;
	out.data.assign(size_t(out.w) * out.h * 4, 0);

	for (auto img = images; img; img = img->next) {
		if (!visible(img)) continue;
		unsigned opacity = 255 - _a(img->color);
		unsigned r = _r(img->color), g = _g(img->color), b = _b(img->color);

		for (int y = 0; y < img->h; ++y) {
			const unsigned char *src = img->bitmap + y * img->stride;
			unsigned char *dst = &out.data[(size_t(img->dst_y - top + y) * out.w + (img->dst_x - left)) * 4];
			for (int x = 0; x < img->w; ++x, dst += 4) {
				unsigned m = src[x];
				if (!m) continue;
				// Coverage times opacity, then "over" on premultiplied BGRA
				unsigned k = div255(m * opacity);
				if (k == 255) { // inside of glyphs: what the formula gives, faster
					dst[0] = b; dst[1] = g; dst[2] = r; dst[3] = 255;
					continue;
				}
				unsigned ck = 255 - k;
				dst[0] = div255(k * b + ck * dst[0]);
				dst[1] = div255(k * g + ck * dst[1]);
				dst[2] = div255(k * r + ck * dst[2]);
				dst[3] = k + div255(ck * dst[3]);
			}
		}
	}

	return true;
}
}

namespace libass {
std::unique_ptr<SubtitlesProvider> Create(std::string const&, agi::BackgroundRunner *br) {
	return agi::make_unique<LibassSubtitlesProvider>(br);
}

void CacheFonts() {
	// Initialize libass
	library = ass_library_init();
	ass_set_message_cb(library, msg_callback, nullptr);

	// Initialize a renderer to force fontconfig to update its cache
	CacheQueue().Async([] {
		auto ass_renderer = ass_renderer_init(library);
		ass_set_fonts(ass_renderer, nullptr, "Sans", 1, nullptr, true);
		ass_renderer_done(ass_renderer);
	});
}

bool LineBounds(AssFile const& subs, AssDialogue const& line, int time, int width, int height, int bounds[4]) {
	// A renderer of its own, on the main thread. The fonts attached to the
	// script are not repeated: the subtitles provider added them to the library.
	static ASS_Renderer *renderer = NewRenderer();
	if (!renderer) return false;

	std::string data = "[Script Info]\n";
	for (auto const& info : subs.Info)
		data += info.GetEntryData() + "\n";
	data += "[V4+ Styles]\n";
	for (auto const& style : subs.Styles)
		data += style.GetEntryData() + "\n";
	data += "[Events]\n" + line.GetEntryData() + "\n";

	ASS_Track *track = ass_read_memory(library, &data[0], data.size(), nullptr);
	if (!track) return false;
	ass_set_frame_size(renderer, width, height);
	ass_set_storage_size(renderer, width, height);

	int left = INT_MAX, top = INT_MAX, right = INT_MIN, bottom = INT_MIN;
	for (ASS_Image *img = ass_render_frame(renderer, track, time, nullptr); img; img = img->next) {
		if (img->type == ASS_Image::IMAGE_TYPE_SHADOW) continue;
		for (int y = 0; y < img->h; ++y) {
			for (int x = 0; x < img->w; ++x) {
				if (!img->bitmap[y * img->stride + x]) continue;
				left = std::min(left, img->dst_x + x);
				right = std::max(right, img->dst_x + x + 1);
				top = std::min(top, img->dst_y + y);
				bottom = std::max(bottom, img->dst_y + y + 1);
			}
		}
	}
	ass_free_track(track);

	if (left >= right) return false;
	bounds[0] = left;
	bounds[1] = top;
	bounds[2] = right;
	bounds[3] = bottom;
	return true;
}
}
