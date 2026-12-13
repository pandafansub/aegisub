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

/// @file subtitle_overlay_gl.cpp
/// @brief OpenGL layer for the subtitles of the Sharp render mode
/// @ingroup video

#include <algorithm>

#include <libaegisub/log.h>

#ifdef HAVE_OPENGL_GL_H
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#include "subtitle_overlay_gl.h"

#include "video_out_gl.h"

#define CHECK_ERROR(cmd) \
	do { \
		cmd; \
		GLenum err = glGetError(); \
		if (err) { \
			LOG_E("video/overlay/gl") << #cmd << " failed with error code " << err; \
			throw VideoOutRenderException(#cmd, err); \
		} \
	} while(0)

namespace {
/// Smallest power of two that is >= n; textures of OpenGL 1.1 need it
int pot(int n) {
	int r = 64;
	while (r < n) r *= 2;
	return r;
}
}

SubtitleOverlayGL::~SubtitleOverlayGL() {
	if (texture) glDeleteTextures(1, &texture);
}

void SubtitleOverlayGL::SetOverlay(SubtitlesOverlay const* overlay) {
	shown_w = shown_h = 0;
	if (!overlay || overlay->w <= 0 || overlay->h <= 0)
		return;

	if (!max_texture_size) {
		CHECK_ERROR(glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size));
		if (max_texture_size < 64) max_texture_size = 64;
	}

	// One transparent texel around the layer, so that filtering at its edges
	// does not pick up what is left in the texture from earlier layers
	int w = std::min(overlay->w, max_texture_size - 2);
	int h = std::min(overlay->h, max_texture_size - 2);
	if (w < overlay->w || h < overlay->h)
		LOG_W("video/overlay/gl") << "Subtitle layer of " << overlay->w << "x" << overlay->h
			<< " cropped to the maximum texture size, " << max_texture_size;

	if (!texture)
		CHECK_ERROR(glGenTextures(1, &texture));
	CHECK_ERROR(glBindTexture(GL_TEXTURE_2D, texture));

	if (w + 2 > tex_w || h + 2 > tex_h) {
		tex_w = std::min(pot(std::max(w + 2, tex_w)), max_texture_size);
		tex_h = std::min(pot(std::max(h + 2, tex_h)), max_texture_size);
		CHECK_ERROR(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tex_w, tex_h, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr));
		CHECK_ERROR(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR));
		CHECK_ERROR(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR));
		CHECK_ERROR(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP));
		CHECK_ERROR(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP));
	}

	CHECK_ERROR(glPixelStorei(GL_UNPACK_ALIGNMENT, 4));
	CHECK_ERROR(glPixelStorei(GL_UNPACK_ROW_LENGTH, overlay->w));
	CHECK_ERROR(glTexSubImage2D(GL_TEXTURE_2D, 0, 1, 1, w, h, GL_BGRA_EXT, GL_UNSIGNED_BYTE, overlay->data.data()));
	CHECK_ERROR(glPixelStorei(GL_UNPACK_ROW_LENGTH, 0));

	// The transparent border
	if (zero.size() < size_t(std::max(w, h) + 2) * 4)
		zero.resize(size_t(std::max(w, h) + 2) * 4, 0);
	CHECK_ERROR(glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w + 2, 1, GL_BGRA_EXT, GL_UNSIGNED_BYTE, zero.data()));
	CHECK_ERROR(glTexSubImage2D(GL_TEXTURE_2D, 0, 0, h + 1, w + 2, 1, GL_BGRA_EXT, GL_UNSIGNED_BYTE, zero.data()));
	CHECK_ERROR(glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 1, 1, h, GL_BGRA_EXT, GL_UNSIGNED_BYTE, zero.data()));
	CHECK_ERROR(glTexSubImage2D(GL_TEXTURE_2D, 0, w + 1, 1, 1, h, GL_BGRA_EXT, GL_UNSIGNED_BYTE, zero.data()));

	geometry = overlay->geometry;
	shown_x = overlay->x;
	shown_y = overlay->y;
	shown_w = w;
	shown_h = h;
}

void SubtitleOverlayGL::Render(int client_w, int client_h, int video_x, int video_y, int video_w, int video_h) {
	if (!HasOverlay() || client_w <= 0 || client_h <= 0) return;

	auto const& g = geometry;
	if (g.video_w <= 0 || g.video_h <= 0) return;

	// From the area the layer was drawn for to the canvas
	double sx = double(video_w) / g.video_w;
	double sy = double(video_h) / g.video_h;
	// The rectangle with its border texel
	double x0 = video_x + (shown_x - 1 - g.video_x) * sx;
	double y0 = video_y + (shown_y - 1 - g.video_y) * sy;
	double x1 = x0 + (shown_w + 2) * sx;
	double y1 = y0 + (shown_h + 2) * sy;
	float u1 = float(shown_w + 2) / tex_w;
	float v1 = float(shown_h + 2) / tex_h;

	CHECK_ERROR(glViewport(0, 0, client_w, client_h));
	CHECK_ERROR(glMatrixMode(GL_PROJECTION));
	CHECK_ERROR(glLoadIdentity());
	CHECK_ERROR(glOrtho(0, client_w, client_h, 0, -1, 1));
	CHECK_ERROR(glMatrixMode(GL_MODELVIEW));
	CHECK_ERROR(glLoadIdentity());

	CHECK_ERROR(glEnable(GL_TEXTURE_2D));
	CHECK_ERROR(glBindTexture(GL_TEXTURE_2D, texture));
	// Default GL_MODULATE with white leaves the texels as they are
	CHECK_ERROR(glColor4f(1.0f, 1.0f, 1.0f, 1.0f));
	// Premultiplied alpha
	CHECK_ERROR(glEnable(GL_BLEND));
	CHECK_ERROR(glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA));

	glBegin(GL_QUADS);
	glTexCoord2f(0, 0);   glVertex2d(x0, y0);
	glTexCoord2f(u1, 0);  glVertex2d(x1, y0);
	glTexCoord2f(u1, v1); glVertex2d(x1, y1);
	glTexCoord2f(0, v1);  glVertex2d(x0, y1);
	CHECK_ERROR(glEnd());

	CHECK_ERROR(glDisable(GL_BLEND));
	CHECK_ERROR(glDisable(GL_TEXTURE_2D));
}
