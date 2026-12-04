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

/// @file combo_box.cpp
/// @brief The combo box used everywhere in Aegisub (Linux implementation)

#include "combo_box.h"

#ifdef __WXGTK__
#include <algorithm>

void ComboBox::SetUp() {
	SetPopupMaxHeight(GetCharHeight() * 25);

	// Escape closes only the open list. Otherwise the dialog closes and
	// destroys this with its list open, which makes wxWidgets assert.
	Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent &evt) {
		if (evt.GetKeyCode() == WXK_ESCAPE && IsPopupShown())
			Dismiss();
		else
			evt.Skip();
	});

	ready = true;
	InvalidateBestSize();
}

ComboBox::~ComboBox() {
	if (IsPopupShown())
		Dismiss();
}

wxSize ComboBox::DoGetBestSize() const {
	// Font lists have thousands of items: the first ones are enough
	wxSize size = wxOwnerDrawnComboBox::DoGetBestSize();
	if (!ready)
		return size;
	int text_width = GetTextExtent(GetValue()).GetWidth();
	unsigned int count = std::min(GetCount(), 500u);
	for (unsigned int i = 0; i < count; ++i)
		text_width = std::max(text_width, GetTextExtent(GetString(i)).GetWidth());
	int button = const_cast<ComboBox *>(this)->GetButtonSize().GetWidth();
	size.x = std::max(size.x, text_width + button + GetCharWidth() * 3);
	return size;
}
#endif
