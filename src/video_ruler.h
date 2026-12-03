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

/// @file video_ruler.h
/// @brief Rulers along the video display, in script coordinates
/// @ingroup video main_ui

#pragma once

#include <libaegisub/signal.h>

#include <wx/window.h>

class VideoDisplay;

/// A ruler along the top (measuring x) or the left (measuring y) of the
/// video display. Dragging from it onto the video adds a guide line.
class VideoRuler final : public wxWindow {
	VideoDisplay *display;
	/// The coordinate the ruler measures: 0 for x, 1 for y
	int axis;
	/// The guide being dragged out of the ruler; -1 if none
	long dragged_guide = -1;
	agi::signal::Connection view_connection;

	/// Offset from the ruler's coordinates to the display's along the axis
	int DisplayOffset() const;

	void OnPaint(wxPaintEvent&);
	void OnMouse(wxMouseEvent& event);
	void OnCaptureLost(wxMouseCaptureLostEvent&);

public:
	VideoRuler(wxWindow *parent, VideoDisplay *display, int axis);
};
