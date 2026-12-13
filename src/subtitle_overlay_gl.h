// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
//
// Aegisub Project http://www.aegisub.org/

/// @file subtitle_overlay_gl.h
/// @brief OpenGL layer for the subtitles of the Sharp render mode
/// @ingroup video

#pragma once

#include "include/aegisub/subtitles_provider.h"

#include <vector>

/// Draws a SubtitlesOverlay over the video. Only the rectangle that has
/// subtitles is uploaded, into a texture that is reused while it fits.
class SubtitleOverlayGL {
	unsigned texture = 0;
	int tex_w = 0, tex_h = 0;
	int max_texture_size = 0;
	/// Transparent texels for the border around the layer
	std::vector<unsigned char> zero;

	/// Geometry and position of the layer being shown
	SubtitlesOverlayGeometry geometry;
	int shown_x = 0, shown_y = 0;
	/// Size of the layer in the texture, in texels; 0 if none. May be
	/// cropped to the maximum texture size.
	int shown_w = 0, shown_h = 0;

	SubtitleOverlayGL(SubtitleOverlayGL const&) = delete;
	SubtitleOverlayGL& operator=(SubtitleOverlayGL const&) = delete;

public:
	SubtitleOverlayGL() = default;
	~SubtitleOverlayGL();

	/// Upload a layer, or stop showing one if overlay is null
	void SetOverlay(SubtitlesOverlay const* overlay);

	/// Whether there is something to draw
	bool HasOverlay() const { return shown_w > 0 && shown_h > 0; }

	/// @brief Draw the layer over the video
	/// @param client_w, client_h Size of the GL canvas, in pixels
	/// @param video_x, video_y, video_w, video_h Where the video is now, in
	///        pixels from the top left of the canvas. The layer is mapped from
	///        the video rectangle it was drawn for to this one, so an old layer
	///        follows zoom and pan until the new one arrives.
	void Render(int client_w, int client_h, int video_x, int video_y, int video_w, int video_h);
};
