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

/// @file video_display.cpp
/// @brief Control displaying a video frame obtained from the video context
/// @ingroup video main_ui
///

#include "video_display.h"
#include "combo_box.h"

#include "ass_file.h"
#include "async_video_provider.h"
#include "command/command.h"
#include "compat.h"
#include "format.h"
#include "include/aegisub/context.h"
#include "include/aegisub/hotkey.h"
#include "include/aegisub/menu.h"
#include "options.h"
#include "project.h"
#include "retina_helper.h"
#include "spline_curve.h"
#include "subtitle_overlay_gl.h"
#include "utils.h"
#include "video_out_gl.h"
#include "video_controller.h"
#include "visual_tool.h"

#include <libaegisub/log.h>
#include <libaegisub/make_unique.h>
#include <libaegisub/util.h>

#include <algorithm>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/split.hpp>
#include <cmath>
#include <cstdint>
#include <wx/menu.h>
#include <wx/textctrl.h>
#include <wx/toolbar.h>

#ifdef HAVE_OPENGL_GL_H
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

/// Attribute list for gl canvases; set the canvases to doublebuffered rgba with an 8 bit stencil buffer
int attribList[] = { WX_GL_RGBA , WX_GL_DOUBLEBUFFER, WX_GL_STENCIL_SIZE, 8, 0 };

#ifdef __WXMSW__
/// Turn off vsync for the current context. On some Windows/driver setups buffer
/// swaps wait for the display refresh, and the redraws triggered by mouse
/// movement over the video then delay WM_TIMER by hundreds of milliseconds.
/// Port of TypesettingTools/Aegisub#748.
static bool DisableVSync() {
	auto address = wglGetProcAddress("wglSwapIntervalEXT");
	// Some drivers return these values instead of null for missing functions
	auto value = reinterpret_cast<std::intptr_t>(address);
	if (value == 0 || value == 1 || value == 2 || value == 3 || value == -1)
		return false;

	using SwapIntervalFunction = BOOL (WINAPI *)(int);
	return reinterpret_cast<SwapIntervalFunction>(address)(0) != FALSE;
}
#elif defined(__WXGTK__)
#include <cstring>
#include <dlfcn.h>

/// wxGTK uses EGL (wx >= 3.2 on Wayland) or GLX: looked up at run time so that
/// neither has to be linked
template<typename Function>
static Function GetSymbol(const char *name) {
	return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

static bool HasExtension(const char *list, const char *name) {
	if (!list) return false;
	size_t len = strlen(name);
	for (const char *p = list; (p = strstr(p, name)); p += len) {
		if ((p == list || p[-1] == ' ') && (p[len] == ' ' || p[len] == '\0'))
			return true;
	}
	return false;
}

static bool DisableVSync() {
	auto egl_get_current_context = GetSymbol<void *(*)()>("eglGetCurrentContext");
	if (egl_get_current_context && egl_get_current_context()) {
		auto egl_get_current_display = GetSymbol<void *(*)()>("eglGetCurrentDisplay");
		auto egl_swap_interval = GetSymbol<unsigned (*)(void *, int)>("eglSwapInterval");
		return egl_get_current_display && egl_swap_interval
			&& egl_swap_interval(egl_get_current_display(), 0);
	}

	auto glx_get_current_context = GetSymbol<void *(*)()>("glXGetCurrentContext");
	auto glx_get_current_display = GetSymbol<void *(*)()>("glXGetCurrentDisplay");
	auto glx_get_current_drawable = GetSymbol<unsigned long (*)()>("glXGetCurrentDrawable");
	auto glx_query_extensions = GetSymbol<const char *(*)(void *, int)>("glXQueryExtensionsString");
	auto glx_get_proc_address = GetSymbol<void *(*)(const unsigned char *)>("glXGetProcAddressARB");
	auto x_default_screen = GetSymbol<int (*)(void *)>("XDefaultScreen");
	if (!glx_get_current_context || !glx_get_current_display || !glx_get_current_drawable ||
		!glx_query_extensions || !glx_get_proc_address || !x_default_screen ||
		!glx_get_current_context())
		return false;

	void *display = glx_get_current_display();
	const char *extensions = glx_query_extensions(display, x_default_screen(display));

	// The function pointers are only valid if the extension is supported
	if (HasExtension(extensions, "GLX_EXT_swap_control")) {
		using SwapIntervalEXT = void (*)(void *, unsigned long, int);
		auto swap_interval = reinterpret_cast<SwapIntervalEXT>(
			glx_get_proc_address(reinterpret_cast<const unsigned char *>("glXSwapIntervalEXT")));
		if (swap_interval) {
			swap_interval(display, glx_get_current_drawable(), 0);
			return true;
		}
	}
	if (HasExtension(extensions, "GLX_MESA_swap_control")) {
		using SwapIntervalMESA = int (*)(unsigned);
		auto swap_interval = reinterpret_cast<SwapIntervalMESA>(
			glx_get_proc_address(reinterpret_cast<const unsigned char *>("glXSwapIntervalMESA")));
		if (swap_interval)
			return swap_interval(0) == 0;
	}
	return false;
}
#endif

/// An OpenGL error occurred while uploading or displaying a frame
class OpenGlException final : public agi::Exception {
public:
	OpenGlException(const char *func, int err)
	: agi::Exception(agi::format("%s failed with error code %d", func, err))
	{ }
};

#define E(cmd) cmd; if (GLenum err = glGetError()) throw OpenGlException(#cmd, err)

VideoDisplay::VideoDisplay(wxToolBar *toolbar, bool freeSize, ComboBox *zoomBox, wxWindow *parent, agi::Context *c)
: wxGLCanvas(parent, -1, attribList)
, autohideTools(OPT_GET("Tool/Visual/Autohide"))
, con(c)
, windowZoomValue(OPT_GET("Video/Default Zoom")->GetInt() * .125 + .125)
, videoZoomValue(1)
, toolBar(toolbar)
, zoomBox(zoomBox)
, freeSize(freeSize)
, retina_helper(agi::make_unique<RetinaHelper>(this))
, scale_factor(retina_helper->GetScaleFactor())
, scale_factor_connection(retina_helper->AddScaleFactorListener([=](int new_scale_factor) {
	double new_zoom = windowZoomValue * new_scale_factor / scale_factor;
	scale_factor = new_scale_factor;
	SetWindowZoom(new_zoom);
}))
{
	zoomBox->SetValue(fmt_wx("%g%%", windowZoomValue * 100.));
	zoomBox->Bind(wxEVT_COMBOBOX, &VideoDisplay::SetZoomFromBox, this);
	zoomBox->Bind(wxEVT_TEXT_ENTER, &VideoDisplay::SetZoomFromBoxText, this);

	con->videoController->Bind(EVT_FRAME_READY, &VideoDisplay::UploadFrameData, this);
	connections = agi::signal::make_vector({
		con->project->AddVideoProviderListener([=](AsyncVideoProvider *) { SetRenderMode(); UpdateSize(); }),
		con->videoController->AddARChangeListener(&VideoDisplay::UpdateSize, this),
		con->ass->AddCommitListener(&VideoDisplay::OnCommit, this),
		OPT_SUB("Colour/Visual Tools/Guides", [=](agi::OptionValue const&) { ViewChanged(); Render(); }),
		OPT_SUB("Video/Subtitle Render Mode", [=](agi::OptionValue const&) { SetRenderMode(); }),
	});
	LoadGuides();
	SetRenderMode();

	Bind(wxEVT_PAINT, std::bind(&VideoDisplay::Render, this));
	Bind(wxEVT_SIZE, &VideoDisplay::OnSizeEvent, this);
	Bind(wxEVT_CONTEXT_MENU, &VideoDisplay::OnContextMenu, this);
	Bind(wxEVT_ENTER_WINDOW, &VideoDisplay::OnMouseEvent, this);
	Bind(wxEVT_CHAR_HOOK, &VideoDisplay::OnKeyDown, this);
	Bind(wxEVT_LEAVE_WINDOW, &VideoDisplay::OnMouseLeave, this);
	Bind(wxEVT_LEFT_DCLICK, &VideoDisplay::OnMouseEvent, this);
	Bind(wxEVT_LEFT_DOWN, &VideoDisplay::OnMouseEvent, this);
	Bind(wxEVT_LEFT_UP, &VideoDisplay::OnMouseEvent, this);
	Bind(wxEVT_MIDDLE_DOWN, &VideoDisplay::OnMouseEvent, this);
	Bind(wxEVT_MIDDLE_UP, &VideoDisplay::OnMouseEvent, this);
	Bind(wxEVT_MOTION, &VideoDisplay::OnMouseEvent, this);
	Bind(wxEVT_MOUSEWHEEL, &VideoDisplay::OnMouseWheel, this);

	SetCursor(wxNullCursor);

	c->videoDisplay = this;

	con->videoController->JumpToFrame(con->videoController->GetFrameN());

	SetLayoutDirection(wxLayout_LeftToRight);
}

VideoDisplay::~VideoDisplay () {
	Unload();
	con->videoController->Unbind(EVT_FRAME_READY, &VideoDisplay::UploadFrameData, this);
}

bool VideoDisplay::InitContext() {
	if (!IsShownOnScreen())
		return false;

	// If this display is in a minimized detached dialog IsShownOnScreen will
	// return true, but the client size is guaranteed to be 0
	if (GetClientSize() == wxSize(0, 0))
		return false;

	if (glContext)
		return SetCurrent(*glContext);

	auto context = agi::make_unique<wxGLContext>(this);
	if (!context->IsOK())
		return false;
	if (!SetCurrent(*context))
		return false;
	glContext = std::move(context);
#if defined(__WXMSW__) || defined(__WXGTK__)
	if (!DisableVSync())
		LOG_W("video/display") << "Could not disable vertical synchronization";
#endif
	return true;
}

void VideoDisplay::UploadFrameData(FrameReadyEvent &evt) {
	if (evt.video_changed)
		pending_frame = evt.frame;
	if (evt.overlay_changed) {
		pending_overlay = evt.overlay;
		overlay_pending = true;
	}
	Render();
}

void VideoDisplay::SetRenderMode() {
	if (auto provider = con->project->VideoProvider())
		provider->SetRenderMode(OPT_GET("Video/Subtitle Render Mode")->GetInt());
}

void VideoDisplay::SendOverlayGeometry(int client_w, int client_h) {
	auto provider = con->project->VideoProvider();
	if (!provider) return;

	SubtitlesOverlayGeometry geometry;
	geometry.width = client_w;
	geometry.height = client_h;
	geometry.video_x = viewport_left;
	geometry.video_y = viewport_top;
	geometry.video_w = viewport_width;
	geometry.video_h = viewport_height;
	geometry.storage_w = provider->GetWidth();
	geometry.storage_h = provider->GetHeight();
	provider->SetOverlayGeometry(geometry);
}

void VideoDisplay::Render() try {
	if (!con->project->VideoProvider() || !InitContext() || (!videoOut && !pending_frame))
		return;

	if (!videoOut)
		videoOut = agi::make_unique<VideoOutGL>();

	if (!tool)
		cmd::call("video/tool/cross", con);

	try {
		if (pending_frame) {
			videoOut->UploadFrameData(*pending_frame);
			pending_frame.reset();
		}
		if (overlay_pending) {
			if (!overlayOut)
				overlayOut = agi::make_unique<SubtitleOverlayGL>();
			overlayOut->SetOverlay(pending_overlay.get());
			pending_overlay.reset();
			overlay_pending = false;
		}
	}
	catch (const VideoOutInitException& err) {
		wxLogError(
			"Failed to initialize video display. Closing other running "
			"programs and updating your video card drivers may fix this.\n"
			"Error message reported: %s",
			err.GetMessage());
		con->project->CloseVideo();
		return;
	}
	catch (const VideoOutRenderException& err) {
		wxLogError(
			"Could not upload video frame to graphics card.\n"
			"Error message reported: %s",
			err.GetMessage());
		return;
	}

	if (videoSize.GetWidth() == 0) videoSize.SetWidth(1);
	if (videoSize.GetHeight() == 0) videoSize.SetHeight(1);

	if (!viewport_height || !viewport_width)
		PositionVideo();

	videoOut->Render(viewport_left, viewport_bottom, viewport_width, viewport_height);

	int client_w, client_h;
	GetClientSize(&client_w, &client_h);

	if (overlayOut && overlayOut->HasOverlay())
		overlayOut->Render(client_w * scale_factor, client_h * scale_factor,
		                   viewport_left, viewport_top, viewport_width, viewport_height);

	E(glViewport(0, 0, client_w * scale_factor, client_h * scale_factor));

	E(glMatrixMode(GL_PROJECTION));
	E(glLoadIdentity());
	E(glOrtho(0.0f, std::max(client_w, 1), std::max(client_h, 1), 0.0f, -1000.0f, 1000.0f));

	if (OPT_GET("Video/Overscan Mask")->GetBool()) {
		double ar = con->videoController->GetAspectRatioValue();

		// Based on BBC's guidelines: http://www.bbc.co.uk/guidelines/dq/pdf/tv/tv_standards_london.pdf
		// 16:9 or wider
		if (ar > 1.75) {
			DrawOverscanMask(.1f, .05f);
			DrawOverscanMask(0.035f, 0.035f);
		}
		// Less wide than 16:9 (use 4:3 standard)
		else {
			DrawOverscanMask(.067f, .05f);
			DrawOverscanMask(0.033f, 0.035f);
		}
	}

	if (OPT_GET("Video/Rulers")->GetBool())
		DrawGuides();

	if ((mouse_pos || !autohideTools->GetBool()) && tool)
		tool->Draw();

	SwapBuffers();
}
catch (const agi::Exception &err) {
	wxLogError(
		"An error occurred trying to render the video frame on the screen.\n"
		"Error message reported: %s",
		err.GetMessage());
	con->project->CloseVideo();
}

void VideoDisplay::DrawOverscanMask(float horizontal_percent, float vertical_percent) const {
	Vector2D v = Vector2D(viewport_width, viewport_height) / scale_factor;
	Vector2D size = Vector2D(horizontal_percent, vertical_percent) * v;

	// Clockwise from top-left
	Vector2D corners[] = {
		size,
		Vector2D(viewport_width / scale_factor - size.X(), size),
		v - size,
		Vector2D(size, viewport_height  / scale_factor - size.Y())
	};

	// Shift to compensate for black bars
	Vector2D pos = Vector2D(viewport_left, viewport_top) / scale_factor;
	for (auto& corner : corners)
		corner = corner + pos;

	int count = 0;
	std::vector<float> points;
	for (size_t i = 0; i < 4; ++i) {
		size_t prev = (i + 3) % 4;
		size_t next = (i + 1) % 4;
		count += SplineCurve(
				(corners[prev] + corners[i] * 4) / 5,
				corners[i], corners[i],
				(corners[next] + corners[i] * 4) / 5)
			.GetPoints(points);
	}

	OpenGLWrapper gl;
	gl.SetFillColour(wxColor(30, 70, 200), .5f);
	gl.SetLineColour(*wxBLACK, 0, 1);

	std::vector<int> vstart(1, 0);
	std::vector<int> vcount(1, count);
	gl.DrawMultiPolygon(points, vstart, vcount, pos, v, true);
}

void VideoDisplay::PositionVideo() {
	auto provider = con->project->VideoProvider();
	if (!provider || !IsShownOnScreen()) return;

	int client_w, client_h;
	GetClientSize(&client_w, &client_h);
	client_w *= scale_factor;
	client_h *= scale_factor;

	viewport_left = 0;
	viewport_bottom = client_h - videoSize.GetHeight();
	viewport_top = 0;
	viewport_width = videoSize.GetWidth();
	viewport_height = videoSize.GetHeight();

	if (freeSize) {
		int vidW = provider->GetWidth();
		int vidH = provider->GetHeight();

		AspectRatio arType = con->videoController->GetAspectRatioType();
		double displayAr = double(client_w) / client_h;
		double videoAr = arType == AspectRatio::Default ? double(vidW) / vidH : con->videoController->GetAspectRatioValue();

		// Window is wider than video, blackbox left/right
		if (displayAr - videoAr > 0.01) {
			int delta = client_w - videoAr * client_h;
			viewport_left = delta / 2;
		}
		// Video is wider than window, blackbox top/bottom
		else if (videoAr - displayAr > 0.01) {
			int delta = client_h - client_w / videoAr;
			viewport_top += delta / 2;
			viewport_bottom += delta / 2;
			viewport_height -= delta;
			viewport_width = viewport_height * videoAr;
		}
	}

	viewport_left += pan_x;
	viewport_top += pan_y;
	viewport_bottom -= pan_y;

	SendOverlayGeometry(client_w, client_h);

	if (tool) {
		tool->SetClientSize(client_w, client_h);
		tool->SetDisplayArea(viewport_left / scale_factor, viewport_top / scale_factor,
		                     viewport_width / scale_factor, viewport_height / scale_factor);
	}
	ViewChanged();
	Render();
}

void VideoDisplay::UpdateSize() {
	auto provider = con->project->VideoProvider();
	if (!provider || !IsShownOnScreen()) return;

	videoSize.Set(provider->GetWidth(), provider->GetHeight());
	videoSize *= windowZoomValue;
	if (con->videoController->GetAspectRatioType() != AspectRatio::Default)
		videoSize.SetWidth(videoSize.GetHeight() * con->videoController->GetAspectRatioValue());

	wxEventBlocker blocker(this);
	if (freeSize) {
		wxWindow *top = GetParent();
		while (!top->IsTopLevel()) top = top->GetParent();

		wxSize oldClientSize = GetClientSize();
		double csAr = (double)oldClientSize.GetWidth() / (double)oldClientSize.GetHeight();
		wxSize newClientSize = wxSize(std::lround(provider->GetHeight() * csAr), provider->GetHeight()) * windowZoomValue / scale_factor;
		wxSize oldSize = top->GetSize();
		top->SetSize(oldSize + (newClientSize - oldClientSize));
		SetClientSize(oldClientSize + (top->GetSize() - oldSize));
	}
	else {
		SetMinClientSize(videoSize / scale_factor);
		SetMaxClientSize(videoSize / scale_factor);

		GetGrandParent()->Layout();
	}
	videoSize *= videoZoomValue;

	PositionVideo();
}

void VideoDisplay::OnSizeEvent(wxSizeEvent &event) {
	if (freeSize) {
		/* If the video is not moved */
		if (videoZoomValue == 1.0f && pan_x == 0 && pan_y == 0)
			videoSize = GetClientSize() * scale_factor;
		/* If the video is moving, we only need to update the size in this case */
		else if (videoSize.GetWidth() == 0 && videoSize.GetHeight() == 0)
			videoSize = GetClientSize() * videoZoomValue * scale_factor;
		windowZoomValue = double(GetClientSize().GetHeight() * scale_factor) / con->project->VideoProvider()->GetHeight();
		zoomBox->ChangeValue(fmt_wx("%g%%", windowZoomValue * 100.));
		con->ass->Properties.video_zoom = windowZoomValue;
		UpdateSize();
	}
	else {
		PositionVideo();
	}
}

void VideoDisplay::OnMouseEvent(wxMouseEvent& event) {
	if (event.ButtonDown())
		SetFocus();

	last_mouse_pos = mouse_pos = event.GetPosition();

	if (event.GetButton() == wxMOUSE_BTN_MIDDLE) {
		if ((panning = event.ButtonDown()))
			pan_last_pos = event.GetPosition();
	}
	if (panning && event.Dragging()) {
		pan_x += event.GetX() - pan_last_pos.X();
		pan_y += event.GetY() - pan_last_pos.Y();
		pan_last_pos = event.GetPosition();

		PositionVideo();
	}

	ViewChanged();
	if (HandleGuideMouse(event))
		return;

	if (tool)
		tool->OnMouseEvent(event);
}

void VideoDisplay::OnMouseLeave(wxMouseEvent& event) {
	mouse_pos = Vector2D();
	ViewChanged();
	if (guide_hover_axis >= 0 && guide_drag.first < 0) {
		SetCursor(cursor_before_guide);
		guide_hover_axis = -1;
	}
	if (tool)
		tool->OnMouseEvent(event);
}

void VideoDisplay::OnMouseWheel(wxMouseEvent& event) {
	if (int wheel = event.GetWheelRotation()) {
		if (ForwardMouseWheelEvent(this, event) && !OPT_GET("Video/Disable Scroll Zoom")->GetBool()) {
			if (OPT_GET("Video/Reverse Zoom")->GetBool()) {
				wheel = -wheel;
			}
			if (event.ControlDown() == OPT_GET("Video/Default to Video Zoom")->GetBool()) {
				SetWindowZoom(windowZoomValue + .125 * (wheel / event.GetWheelDelta()));
			} else {
				SetVideoZoom(wheel / event.GetWheelDelta());
			}
		}
	}
}

void VideoDisplay::OnContextMenu(wxContextMenuEvent&) {
	if (!context_menu) context_menu = menu::GetMenu("video_context", (wxID_HIGHEST + 1) + 9000, con);
	SetCursor(wxNullCursor);
	menu::OpenPopupMenu(context_menu.get(), this);
}

void VideoDisplay::OnKeyDown(wxKeyEvent &event) {
	hotkey::check("Video", con, event);
}

void VideoDisplay::ResetPan() {
	pan_x = pan_y = 0;
	videoZoomValue = 1;
	UpdateSize();
	PositionVideo();
}

void VideoDisplay::SetWindowZoom(double value) {
	if (value == 0) return;
	value = std::max(value, .125);
	pan_x *= value / windowZoomValue;
	pan_y *= value / windowZoomValue;
	windowZoomValue = value;
	size_t selIndex = windowZoomValue / .125 - 1;
	if (selIndex < zoomBox->GetCount())
		zoomBox->SetSelection(selIndex);
	zoomBox->ChangeValue(fmt_wx("%g%%", windowZoomValue * 100.));
	con->ass->Properties.video_zoom = windowZoomValue;
	UpdateSize();
}

void VideoDisplay::SetVideoZoom(int step) {
	if (step == 0) return;
	double newVideoZoom = videoZoomValue + (.125 * step) * videoZoomValue;
	if (newVideoZoom < 0.125 || newVideoZoom > 10.0)
		return;

	// With the current blackbox algorithm in PositionVideo(), viewport_{width,height} could go negative. Stop that here
	wxSize cs = GetClientSize();
	wxSize videoNewSize = videoSize * (newVideoZoom / videoZoomValue);
	float windowAR = (float)cs.GetWidth() / cs.GetHeight();
	float videoAR = (float)videoNewSize.GetWidth() / videoNewSize.GetHeight();
	if (windowAR < videoAR) {
		int delta = cs.GetHeight() - cs.GetWidth() / videoAR;
		if (videoNewSize.GetHeight() - delta < 0)
			return;
	}

	// Mouse coordinates, relative to the video, at the current zoom level
	Vector2D mp = last_mouse_pos - Vector2D(viewport_left, viewport_top) / scale_factor;

	// The video size will change by this many pixels
	int pixelChangeW = std::lround(videoSize.GetWidth() * (newVideoZoom / videoZoomValue - 1.0));
	int pixelChangeH = std::lround(videoSize.GetHeight() * (newVideoZoom / videoZoomValue - 1.0));

	AsyncVideoProvider *provider = con->project->VideoProvider();
	double arfactor = (double) provider->GetHeight() * (double) videoSize.GetWidth() / (double) provider->GetWidth() / (double) videoSize.GetHeight();

	pan_x -= pixelChangeW * (mp.X() / videoSize.GetWidth() * arfactor);
	pan_y -= pixelChangeH * (mp.Y() / videoSize.GetHeight());

	videoZoomValue = newVideoZoom;
	UpdateSize();
}

void VideoDisplay::SetZoomFromBox(wxCommandEvent &) {
	int sel = zoomBox->GetSelection();
	if (sel != wxNOT_FOUND) {
		windowZoomValue = (sel + 1) * .125;
		con->ass->Properties.video_zoom = windowZoomValue;
		UpdateSize();
	}
}

void VideoDisplay::SetZoomFromBoxText(wxCommandEvent &) {
	wxString strValue = zoomBox->GetValue();
	if (strValue.EndsWith("%"))
		strValue.RemoveLast();

	double value;
	if (strValue.ToDouble(&value))
		SetWindowZoom(value / 100.);
}

void VideoDisplay::SetTool(std::unique_ptr<VisualToolBase> new_tool) {
	// Set the tool first to prevent repeated initialization from VideoDisplay::Render
	tool = std::move(new_tool);

	// Hide the tool bar first to eliminate unecessary size changes
	toolBar->Show(false);
	toolBar->ClearTools();
	tool->SetToolbar(toolBar);

	// Update size as the new typesetting tool may have changed the subtoolbar size
	if (!freeSize)
		UpdateSize();
	else {
		// UpdateSize fits the window to the video, which we don't want to do
		GetGrandParent()->Layout();
		tool->SetDisplayArea(viewport_left / scale_factor, viewport_top / scale_factor,
		                     viewport_width / scale_factor, viewport_height / scale_factor);
	}
}

bool VideoDisplay::ToolIsType(std::type_info const& type) const {
	return tool && typeid(*tool) == type;
}

Vector2D VideoDisplay::GetMousePosition() const {
	return last_mouse_pos ? tool->ToScriptCoords(last_mouse_pos) : last_mouse_pos;
}

void VideoDisplay::Unload() {
	if (glContext) {
		SetCurrent(*glContext);
	}
	videoOut.reset();
	overlayOut.reset();
	tool.reset();
	glContext.reset();
	pending_frame.reset();
	pending_overlay.reset();
	overlay_pending = false;
}

void VideoDisplay::OnCommit(int type) {
	if (type == AssFile::COMMIT_NEW)
		LoadGuides();
	else if (type & AssFile::COMMIT_SCRIPTINFO)
		ViewChanged();
}

void VideoDisplay::LoadGuides() {
	guides[0].clear();
	guides[1].clear();
	guide_drag = {-1, 0};

	std::vector<std::string> tokens;
	boost::split(tokens, con->ass->Properties.video_guides, boost::is_any_of(";"));
	for (auto const& token : tokens) {
		double value;
		if (token.size() > 1 && (token[0] == 'x' || token[0] == 'y') && agi::util::try_parse(token.substr(1), &value))
			guides[token[0] == 'y'].push_back(value);
	}
	ViewChanged();
	Render();
}

void VideoDisplay::SaveGuides() {
	std::string value;
	for (int axis : {0, 1}) {
		for (double guide : guides[axis]) {
			if (!value.empty()) value += ';';
			value += (axis ? 'y' : 'x') + float_to_string(guide);
		}
	}
	con->ass->Properties.video_guides = value;
}

int VideoDisplay::ScriptResolution(int axis) const {
	int script_w, script_h;
	con->ass->GetResolution(script_w, script_h);
	return axis ? script_h : script_w;
}

double VideoDisplay::WindowToScript(int axis, double window) const {
	double pos = double(axis ? viewport_top : viewport_left) / scale_factor;
	double size = double(axis ? viewport_height : viewport_width) / scale_factor;
	return size > 0 ? (window - pos) * ScriptResolution(axis) / size : 0;
}

double VideoDisplay::ScriptToWindow(int axis, double script) const {
	double pos = double(axis ? viewport_top : viewport_left) / scale_factor;
	double size = double(axis ? viewport_height : viewport_width) / scale_factor;
	return script * size / ScriptResolution(axis) + pos;
}

void VideoDisplay::DrawGuides() const {
	int client_w, client_h;
	GetClientSize(&client_w, &client_h);

	OpenGLWrapper gl;
	auto draw = [&](int axis, double value) {
		double pos = std::floor(ScriptToWindow(axis, value)) + .5;
		if (axis)
			gl.DrawLine(Vector2D(0, pos), Vector2D(client_w, pos));
		else
			gl.DrawLine(Vector2D(pos, 0), Vector2D(pos, client_h));
	};

	// A light line on a dark one, to stand out on any picture
	const wxColour colour = to_wx(OPT_GET("Colour/Visual Tools/Guides")->GetColor());
	for (auto const& pass : {std::make_pair(*wxBLACK, 3), std::make_pair(colour, 1)}) {
		gl.SetLineColour(pass.first, pass.second > 1 ? .6f : 1.f, pass.second);
		for (int axis : {0, 1})
			for (double value : guides[axis])
				draw(axis, value);
	}

	// What the handle being dragged snapped to
	for (auto const& pass : {std::make_pair(*wxBLACK, 4), std::make_pair(wxColour(255, 0, 128), 2)}) {
		gl.SetLineColour(pass.first, 1.f, pass.second);
		for (int axis : {0, 1})
			if (is_snapped[axis])
				draw(axis, snapped[axis]);
	}
}

Vector2D VideoDisplay::Snap(Vector2D point, bool x, bool y, std::vector<double> const offsets[2]) {
	is_snapped[0] = is_snapped[1] = false;
	if (!OPT_GET("Video/Rulers")->GetBool() || !OPT_GET("Video/Snap")->GetBool())
		return point;

	double coords[] = {point.X(), point.Y()};
	const bool axes[] = {x, y};
	for (int axis : {0, 1}) {
		if (!axes[axis]) continue;
		const double size = ScriptResolution(axis);
		std::vector<double> targets = guides[axis];
		targets.insert(targets.end(), {0., size / 2, size});

		double best = 8; // pixels
		double snapped_offset = 0;
		for (double target : targets) {
			for (double offset : offsets[axis]) {
				const double distance = std::abs(ScriptToWindow(axis, target) - (coords[axis] + offset));
				if (distance <= best) {
					best = distance;
					snapped[axis] = target;
					snapped_offset = offset;
					is_snapped[axis] = true;
				}
			}
		}
		if (!is_snapped[axis]) continue;
		coords[axis] = ScriptToWindow(axis, snapped[axis]) - snapped_offset;
		// Snapped by another point than itself (the text's edge): keep it on a
		// whole script coordinate rather than give it the edge's fraction
		if (snapped_offset != 0)
			coords[axis] = ScriptToWindow(axis, std::round(WindowToScript(axis, coords[axis])));
	}
	return Vector2D(coords[0], coords[1]);
}

void VideoDisplay::EndSnap() {
	if (!is_snapped[0] && !is_snapped[1]) return;
	is_snapped[0] = is_snapped[1] = false;
	Render();
}

std::pair<int, size_t> VideoDisplay::GuideAt(Vector2D point) const {
	std::pair<int, size_t> found{-1, 0};
	double best = 4; // pixels
	for (int axis : {0, 1}) {
		for (size_t i = 0; i < guides[axis].size(); ++i) {
			double distance = std::abs(ScriptToWindow(axis, guides[axis][i]) - (axis ? point.Y() : point.X()));
			if (distance <= best) {
				best = distance;
				found = {axis, i};
			}
		}
	}
	return found;
}

bool VideoDisplay::HandleGuideMouse(wxMouseEvent& event) {
	Vector2D pos = event.GetPosition();
	if (guide_drag.first >= 0) {
		int axis = guide_drag.first;
		if (event.LeftIsDown()) {
			MoveGuide(axis, guide_drag.second, axis ? pos.Y() : pos.X());
			return true;
		}
		// Dropped out of the display, e.g. back on a ruler: remove it
		bool outside = !GetClientRect().Contains(event.GetPosition());
		auto drag = guide_drag;
		guide_drag = {-1, 0};
		if (HasCapture())
			ReleaseMouse();
		EndGuideMove(drag.first, drag.second, outside);
		return true;
	}

	if (!OPT_GET("Video/Rulers")->GetBool() || panning)
		return false;

	// The visual tool's handles take precedence
	auto hover = tool && tool->IsHoveringFeature() ? std::make_pair(-1, size_t(0)) : GuideAt(pos);
	if (hover.first != guide_hover_axis) {
		if (guide_hover_axis < 0)
			cursor_before_guide = GetCursor();
		SetCursor(hover.first < 0 ? cursor_before_guide : wxCursor(hover.first ? wxCURSOR_SIZENS : wxCURSOR_SIZEWE));
		guide_hover_axis = hover.first;
	}

	if (hover.first >= 0 && event.LeftDown()) {
		guide_drag = hover;
		CaptureMouse();
		return true;
	}
	return false;
}

size_t VideoDisplay::AddGuide(int axis, double script) {
	guides[axis].push_back(std::round(script));
	ViewChanged();
	Render();
	return guides[axis].size() - 1;
}

void VideoDisplay::MoveGuide(int axis, size_t index, double window) {
	if (index >= guides[axis].size()) return;
	guides[axis][index] = std::round(WindowToScript(axis, window));
	ViewChanged();
	Render();
}

void VideoDisplay::EndGuideMove(int axis, size_t index, bool remove) {
	if (remove && index < guides[axis].size())
		guides[axis].erase(guides[axis].begin() + index);
	SaveGuides();
	ViewChanged();
	Render();
}

void VideoDisplay::ClearGuides() {
	guides[0].clear();
	guides[1].clear();
	guide_drag = {-1, 0};
	SaveGuides();
	ViewChanged();
	Render();
}
