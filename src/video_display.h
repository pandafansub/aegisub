// Copyright (c) 2005-2010, Rodrigo Braz Monteiro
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

/// @file video_display.h
/// @see video_display.cpp
/// @ingroup video main_ui
///

#include <libaegisub/signal.h>

#include "vector2d.h"
#include "visual_tool_vector_clip.h"

#include <memory>
#include <typeinfo>
#include <vector>
#include <wx/glcanvas.h>

// Prototypes
class RetinaHelper;
class SubtitleOverlayGL;
class VideoController;
class VideoOutGL;
class VisualToolBase;
class ComboBox;
class wxTextCtrl;
class wxToolBar;
struct FrameReadyEvent;
struct SubtitlesOverlay;
struct VideoFrame;

namespace agi {
	struct Context;
	class OptionValue;
}

class VideoDisplay final : public wxGLCanvas {
	/// Signals the display is connected to
	std::vector<agi::signal::Connection> connections;

	const agi::OptionValue* autohideTools;

	agi::Context *con;

	std::unique_ptr<wxMenu> context_menu;

	/// The size of the video in screen at the current zoom level, which may not
	/// be the same as the actual client size of the display
	wxSize videoSize;

	Vector2D last_mouse_pos, mouse_pos;

	/// Screen pixels between the left of the canvas and the left of the video
	int viewport_left = 0;
	/// The width of the video in screen pixels
	int viewport_width = 0;
	/// Screen pixels between the bottom of the canvas and the bottom of the video; used for glViewport
	int viewport_bottom = 0;
	/// Screen pixels between the bottom of the canvas and the top of the video; used for coordinate space conversion
	int viewport_top = 0;
	/// The height of the video in screen pixels
	int viewport_height = 0;

	/// The current window zoom level, where 1.0 = 100%
	double windowZoomValue;
	/// The current video zoom level, where 1.0 = 100% relative to the display window size
	double videoZoomValue;

	/// The last position of the mouse, when dragging
	Vector2D pan_last_pos;
	/// True if middle mouse button is down, and we should update pan_{x,y}
	bool panning = false;
	/// The current video pan offset width
	int pan_x = 0;
	/// The current video pan offset height
	int pan_y = 0;

	/// The video renderer
	std::unique_ptr<VideoOutGL> videoOut;

	/// The active visual typesetting tool
	std::unique_ptr<VisualToolBase> tool;
	/// The toolbar used by individual typesetting tools
	wxToolBar* toolBar;

	/// The OpenGL context for this display
	std::unique_ptr<wxGLContext> glContext;

	/// The dropdown box for selecting zoom levels
	ComboBox *zoomBox;

	/// Whether the display can be freely resized by the user
	bool freeSize;

	/// Frame which will replace the currently visible frame on the next render
	std::shared_ptr<VideoFrame> pending_frame;

	/// Subtitles of the Sharp render mode, drawn over the video
	std::unique_ptr<SubtitleOverlayGL> overlayOut;
	/// Layer to upload on the next render, if overlay_pending; null clears it
	std::shared_ptr<SubtitlesOverlay> pending_overlay;
	bool overlay_pending = false;

	/// Tell the video provider how the subtitles should be drawn
	void SetRenderMode();
	/// Tell the video provider where the video is shown, for Sharp
	void SendOverlayGeometry(int client_w, int client_h);

	std::unique_ptr<RetinaHelper> retina_helper;
	int scale_factor;
	agi::signal::Connection scale_factor_connection;

	/// Guide lines in script coordinates: guides[0] are vertical lines at
	/// these x, guides[1] horizontal lines at these y
	std::vector<double> guides[2];
	/// The guide being dragged on the display, as {axis, index}; axis -1 if none
	std::pair<int, size_t> guide_drag{-1, 0};
	/// The axis of the guide under the mouse; -1 if none
	int guide_hover_axis = -1;
	/// The cursor to restore when the mouse leaves a guide
	wxCursor cursor_before_guide;
	/// What the last Snap snapped to on each axis, in script coordinates, if anything
	double snapped[2] = {0, 0};
	bool is_snapped[2] = {false, false};

	/// The view (position, zoom, mouse, guides) changed; for the rulers
	agi::signal::Signal<> ViewChanged;

	void OnCommit(int type);
	void LoadGuides();
	void SaveGuides();
	void DrawGuides() const;
	/// The guide within a few pixels of a point in window coordinates; axis -1 if none
	std::pair<int, size_t> GuideAt(Vector2D point) const;
	/// Handle the mouse for moving guides; true if the event was used
	bool HandleGuideMouse(wxMouseEvent& event);

	/// @brief Draw an overscan mask
	/// @param horizontal_percent The percent of the video reserved horizontally
	/// @param vertical_percent The percent of the video reserved vertically
	void DrawOverscanMask(float horizontal_percent, float vertical_percent) const;

	/// Upload the image for the current frame to the video card
	void UploadFrameData(FrameReadyEvent&);

	/// @brief Initialize the gl context and set the active context to this one
	/// @return Could the context be set?
	bool InitContext();

	/// @brief Set the size of the display based on the current zoom and video resolution
	void UpdateSize();
	void PositionVideo();
	/// Set the zoom level to that indicated by the dropdown
	void SetZoomFromBox(wxCommandEvent&);
	/// Set the zoom level to that indicated by the text
	void SetZoomFromBoxText(wxCommandEvent&);

	/// @brief Key event handler
	void OnKeyDown(wxKeyEvent &event);
	/// @brief Mouse event handler
	void OnMouseEvent(wxMouseEvent& event);
	void OnMouseWheel(wxMouseEvent& event);
	void OnMouseLeave(wxMouseEvent& event);
	/// @brief Recalculate video positioning and scaling when the available area or zoom changes
	void OnSizeEvent(wxSizeEvent &event);
	void OnContextMenu(wxContextMenuEvent&);

public:
	/// @brief Constructor
	VideoDisplay(
		wxToolBar *visualSubToolBar,
		bool isDetached,
		ComboBox *zoomBox,
		wxWindow* parent,
		agi::Context *context);
	~VideoDisplay();

	/// @brief Render the currently visible frame
	void Render();

	/// @brief Set the zoom level
	/// @param value The new zoom level
	void SetWindowZoom(double value);
	void SetVideoZoom(int step);
	/// @brief Get the current zoom level
	double GetZoom() const { return windowZoomValue; }

	/// @brief Reset the video pan
	void ResetPan();

	/// Get the last seen position of the mouse in script coordinates
	Vector2D GetMousePosition() const;

	void SetTool(std::unique_ptr<VisualToolBase> new_tool);

	void SetSubTool(int subtool) const { tool->SetSubTool(subtool); };

	bool ToolIsType(std::type_info const& type) const;

	int GetSubTool() const { return tool->GetSubTool(); };

	/// Discard all OpenGL state
	void Unload();

	// Rulers and guides. Window coordinates are the display's client
	// coordinates; axis 0 is x and axis 1 is y.

	bool HasVideo() const { return viewport_width > 0 && viewport_height > 0; }
	/// The script's resolution along an axis
	int ScriptResolution(int axis) const;
	/// Convert a coordinate along an axis between window and script coordinates
	double WindowToScript(int axis, double window) const;
	double ScriptToWindow(int axis, double script) const;
	/// The last position of the mouse over the display, or a null vector if it isn't over it
	Vector2D GetMouseWindowPosition() const { return mouse_pos; }
	std::vector<double> const& GetGuides(int axis) const { return guides[axis]; }
	/// Add a guide at a script coordinate; returns its index for MoveGuide
	size_t AddGuide(int axis, double script);
	/// Move a guide to a window coordinate, rounded to a whole script coordinate
	void MoveGuide(int axis, size_t index, double window);
	/// Finish moving a guide, removing it instead if remove is set
	void EndGuideMove(int axis, size_t index, bool remove);
	void ClearGuides();
	/// Snap a point in window coordinates, on the axes asked for, so that the
	/// point plus one of its offsets on that axis (in window coordinates)
	/// lands on the nearest guide or edge or centre of the video within a few
	/// pixels, when snapping is on. What it snapped to is highlighted until
	/// EndSnap.
	Vector2D Snap(Vector2D point, bool x, bool y, std::vector<double> const offsets[2]);
	void EndSnap();
	DEFINE_SIGNAL_ADDERS(ViewChanged, AddViewChangeListener)
};
