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

#include "video_ruler.h"

#include "compat.h"
#include "options.h"
#include "video_display.h"

#include <cmath>
#include <string>
#include <wx/dcbuffer.h>
#include <wx/intl.h>
#include <wx/settings.h>

VideoRuler::VideoRuler(wxWindow *parent, VideoDisplay *display, int axis)
: wxWindow(parent, -1)
, display(display)
, axis(axis)
, view_connection(display->AddViewChangeListener([this] { Refresh(false); }))
{
	SetBackgroundStyle(wxBG_STYLE_PAINT);
#if wxCHECK_VERSION(3, 1, 0)
	int thickness = FromDIP(18);
#else
	int thickness = int(18 * GetContentScaleFactor());
#endif
	SetMinSize(axis ? wxSize(thickness, -1) : wxSize(-1, thickness));
	SetToolTip(_("Drag onto the video to add a guide. Drag a guide off the video to remove it."));

	Bind(wxEVT_PAINT, &VideoRuler::OnPaint, this);
	Bind(wxEVT_LEFT_DOWN, &VideoRuler::OnMouse, this);
	Bind(wxEVT_LEFT_UP, &VideoRuler::OnMouse, this);
	Bind(wxEVT_MOTION, &VideoRuler::OnMouse, this);
	Bind(wxEVT_MOUSE_CAPTURE_LOST, &VideoRuler::OnCaptureLost, this);
}

int VideoRuler::DisplayOffset() const {
	wxPoint ruler = ClientToScreen(wxPoint(0, 0));
	wxPoint video = display->ClientToScreen(wxPoint(0, 0));
	return axis ? ruler.y - video.y : ruler.x - video.x;
}

void VideoRuler::OnPaint(wxPaintEvent&) {
	wxAutoBufferedPaintDC dc(this);
	wxSize size = GetClientSize();
	const int length = axis ? size.GetHeight() : size.GetWidth();
	const int thickness = axis ? size.GetWidth() : size.GetHeight();
	// A point at a position along the ruler and a depth across it, the video being at depth thickness
	auto point = [&](int along, int across) { return axis ? wxPoint(across, along) : wxPoint(along, across); };

	const wxColour text = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
	dc.SetBackground(wxBrush(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE)));
	dc.Clear();
	if (!display->HasVideo()) return;

	const int offset = DisplayOffset();
	auto to_ruler = [&](double script) { return display->ScriptToWindow(axis, script) - offset; };
	auto to_script = [&](double ruler) { return display->WindowToScript(axis, ruler + offset); };

	// The script's area
	int start = std::lround(to_ruler(0)), end = std::lround(to_ruler(display->ScriptResolution(axis)));
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW)));
	dc.DrawRectangle(wxRect(point(start, 0), point(end, thickness)));

	// Ticks: labelled ones at least 50 pixels apart
	const double pixels_per_unit = to_ruler(1) - to_ruler(0);
	if (pixels_per_unit > 0) {
		static const int steps[] = {1, 2, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000};
		int major = steps[0];
		for (int step : steps) {
			major = step;
			if (step * pixels_per_unit >= 50) break;
		}
		const int subdivisions = major == 1 ? 1 : major % 10 == 0 && major * pixels_per_unit >= 100 ? 10 : major % 5 == 0 ? 5 : 2;
		const double minor = double(major) / subdivisions;

		dc.SetPen(wxPen(text));
		dc.SetFont(GetFont().Smaller());
		dc.SetTextForeground(text);
		const long first = std::lround(std::floor(to_script(0) / minor));
		const long last = std::lround(std::ceil(to_script(length) / minor));
		for (long i = first; i <= last; ++i) {
			const int pos = std::lround(to_ruler(i * minor));
			const bool labelled = i % subdivisions == 0;
			const int tick = labelled ? thickness : subdivisions == 10 && i % 5 == 0 ? thickness / 2 : thickness / 4;
			dc.DrawLine(point(pos, thickness - tick), point(pos, thickness));
			if (!labelled) continue;

			wxString label = std::to_string(std::lround(i * minor));
			if (axis)
				dc.DrawRotatedText(label, 0, pos + 2 + dc.GetTextExtent(label).GetWidth(), 90);
			else
				dc.DrawText(label, pos + 2, 0);
		}
	}

	// Guides across this ruler's axis
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(to_wx(OPT_GET("Colour/Visual Tools/Guides")->GetColor())));
	for (double guide : display->GetGuides(axis)) {
		const int pos = std::lround(to_ruler(guide));
		wxPoint marker[] = {point(pos - 4, thickness - 6), point(pos + 4, thickness - 6), point(pos, thickness)};
		dc.DrawPolygon(3, marker);
	}

	// The mouse
	if (Vector2D mouse = display->GetMouseWindowPosition()) {
		const int pos = std::lround((axis ? mouse.Y() : mouse.X()) - offset);
		dc.SetPen(wxPen(wxColour(220, 0, 0)));
		dc.DrawLine(point(pos, 0), point(pos, thickness));
	}

	// Border on the video's side
	dc.SetPen(wxPen(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNSHADOW)));
	dc.DrawLine(point(0, thickness - 1), point(length, thickness - 1));
}

void VideoRuler::OnMouse(wxMouseEvent& event) {
	// Dragging from the top ruler makes a horizontal guide, from the left one a vertical guide
	const int guide_axis = 1 - axis;
	const wxPoint pos = display->ScreenToClient(ClientToScreen(event.GetPosition()));
	const double along = guide_axis ? pos.y : pos.x;

	if (dragged_guide >= 0) {
		if (event.LeftIsDown()) {
			display->MoveGuide(guide_axis, dragged_guide, along);
			return;
		}
		// Not dropped on the video: cancel
		const wxSize size = display->GetClientSize();
		const bool outside = pos.x < 0 || pos.y < 0 || pos.x >= size.GetWidth() || pos.y >= size.GetHeight();
		const long index = dragged_guide;
		dragged_guide = -1;
		if (HasCapture())
			ReleaseMouse();
		display->EndGuideMove(guide_axis, index, outside);
	}
	else if (event.LeftDown() && display->HasVideo()) {
		dragged_guide = display->AddGuide(guide_axis, display->WindowToScript(guide_axis, along));
		CaptureMouse();
	}
}

void VideoRuler::OnCaptureLost(wxMouseCaptureLostEvent&) {
	if (dragged_guide >= 0) {
		const long index = dragged_guide;
		dragged_guide = -1;
		display->EndGuideMove(1 - axis, index, false);
	}
}
