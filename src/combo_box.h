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

/// @file combo_box.h
/// @brief The combo box (drop-down list) used everywhere in Aegisub
///
/// On Linux, GTK's own combo box shows its list as a menu that can close
/// right after opening, and grows as tall as the screen with many items. There
/// this is a wxOwnerDrawnComboBox instead: same interface and events, with a
/// list of bounded height. Elsewhere it is the native wxComboBox.

#pragma once

#include <utility>

#ifdef __WXGTK__
#include <wx/odcombo.h>

class ComboBox : public wxOwnerDrawnComboBox {
	/// Created: before that, the base class asks for the best size while the
	/// window does not exist yet, and measuring text would crash
	bool ready = false;

	wxSize DoGetBestSize() const override;

public:
	ComboBox() = default;
	~ComboBox();

	/// The constructors of wxComboBox
	template<typename... Args>
	ComboBox(wxWindow *parent, Args&&... args)
	: wxOwnerDrawnComboBox(parent, std::forward<Args>(args)...)
	{
		SetUp();
	}

	/// For two-step creation: call after Create
	void SetUp();

	/// The selected item, as with wxComboBox (wxTextEntry has one for the
	/// selected text)
	wxString GetStringSelection() const { return wxItemContainerImmutable::GetStringSelection(); }

	/// As with wxComboBox (wxWidgets 3.0 does not have it for this control)
	bool IsListEmpty() const { return GetCount() == 0; }
};
#else
#include <wx/combobox.h>

class ComboBox : public wxComboBox {
public:
	ComboBox() = default;

	template<typename... Args>
	ComboBox(wxWindow *parent, Args&&... args)
	: wxComboBox(parent, std::forward<Args>(args)...)
	{
	}

	void SetUp() { }
};
#endif
