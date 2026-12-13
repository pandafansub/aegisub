// Copyright (c) 2007, Rodrigo Braz Monteiro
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

/// @file subtitles_provider.h
/// @brief Declaration of base-class for subtitle renderers
/// @ingroup main_headers subtitle_rendering
///

#pragma once

#include <memory>
#include <string>
#include <tuple>
#include <vector>

class AssFile;
struct VideoFrame;

/// Where the subtitles are shown on screen, for a provider that draws them
/// on a layer of their own
struct SubtitlesOverlayGeometry {
	/// Size of the area the layer covers: the visible part of the display, in pixels
	int width = 0, height = 0;
	/// Rectangle of the video in that area; it goes past the area when zoomed in
	int video_x = 0, video_y = 0, video_w = 0, video_h = 0;
	/// Resolution of the video itself
	int storage_w = 0, storage_h = 0;

	auto Tie() const { return std::tie(width, height, video_x, video_y, video_w, video_h, storage_w, storage_h); }
	bool operator==(SubtitlesOverlayGeometry const& o) const { return Tie() == o.Tie(); }
	bool operator!=(SubtitlesOverlayGeometry const& o) const { return Tie() != o.Tie(); }
	bool IsValid() const {
		return width > 0 && height > 0 && video_w > 0 && video_h > 0 && storage_w > 0 && storage_h > 0;
	}
};

/// Subtitles drawn on a transparent layer. Only the rectangle that has
/// subtitles in it is kept.
struct SubtitlesOverlay {
	/// Premultiplied BGRA, w * h pixels with no padding
	std::vector<unsigned char> data;
	/// Position and size of the rectangle in the area of the geometry
	int x = 0, y = 0, w = 0, h = 0;
	/// The geometry the layer was drawn for
	SubtitlesOverlayGeometry geometry;
};

class SubtitlesProvider {
	std::vector<char> buffer;
	virtual void LoadSubtitles(const char *data, size_t len)=0;

public:
	virtual ~SubtitlesProvider() = default;
	void LoadSubtitles(AssFile *subs, int time = -1);
	virtual void DrawSubtitles(VideoFrame &dst, double time)=0;
	virtual void Reinitialize() { }

	/// Whether the provider can draw on a layer of its own with DrawOverlay
	virtual bool SupportsOverlay() const { return false; }
	/// Draw the subtitles at the given time on a transparent layer
	/// @param force Draw even if nothing changed since the last call
	/// @return false if nothing changed since the last call, leaving out alone
	virtual bool DrawOverlay(double time, SubtitlesOverlayGeometry const& geometry, bool force, SubtitlesOverlay &out) { return false; }
};

namespace agi { class BackgroundRunner; }

struct SubtitlesProviderFactory {
	static std::unique_ptr<SubtitlesProvider> GetProvider(agi::BackgroundRunner *br);
	static std::vector<std::string> GetClasses();
};
