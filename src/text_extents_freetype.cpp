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

/// @file text_extents_freetype.cpp
/// @brief aegisub.text_extents without a GUI, with fontconfig, FreeType and HarfBuzz
///
/// Gives the values GDI gives on Windows, the way Pykara does: the font is
/// scaled so that usWinAscent + usWinDescent is the font size, and the
/// advances are shaped without kerning or ligatures.

#include "text_extents_freetype.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include FT_TRUETYPE_TAGS_H
#include <hb.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

namespace {
struct CachedFont {
	hb_font_t *hb = nullptr;
	double cell_height = 0; ///< In font units
	double descent = 0;
	double extlead = 0;
};

std::mutex mutex;
FT_Library library = nullptr;
std::map<std::tuple<std::string, bool, bool>, std::unique_ptr<CachedFont>> fonts;

/// The file fontconfig picks for a family, or a substitute as GDI would
bool FindFont(std::string const& family, bool bold, bool italic, std::string *file, int *index) {
	FcPattern *pattern = FcPatternCreate();
	FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8 *>(family.c_str()));
	FcPatternAddInteger(pattern, FC_WEIGHT, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
	FcPatternAddInteger(pattern, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
	FcPatternAddBool(pattern, FC_SCALABLE, FcTrue);
	FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
	FcDefaultSubstitute(pattern);

	FcResult result;
	FcPattern *match = FcFontMatch(nullptr, pattern, &result);
	FcPatternDestroy(pattern);
	if (!match) return false;

	FcChar8 *path = nullptr;
	bool found = FcPatternGetString(match, FC_FILE, 0, &path) == FcResultMatch && path;
	if (found) {
		*file = reinterpret_cast<const char *>(path);
		if (FcPatternGetInteger(match, FC_INDEX, 0, index) != FcResultMatch)
			*index = 0;
	}
	FcPatternDestroy(match);
	return found;
}

/// The metrics of a font that GDI would use (see get_gdi_metrics in Pykara)
bool ReadMetrics(std::string const& file, int index, CachedFont *font) {
	if (!library && FT_Init_FreeType(&library))
		return false;

	FT_Face face;
	if (FT_New_Face(library, file.c_str(), index, &face))
		return false;

	auto os2 = static_cast<TT_OS2 *>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
	if (os2 && os2->usWinAscent != 0) {
		font->descent = os2->usWinDescent;
		font->cell_height = (double)os2->usWinAscent + os2->usWinDescent;
		if (font->cell_height <= 0)
			font->cell_height = face->units_per_EM;

		FT_ULong length = 0;
		bool cff = FT_Load_Sfnt_Table(face, TTAG_CFF, 0, nullptr, &length) == 0;
		if (!cff) {
			double typo_height = (double)os2->sTypoAscender - os2->sTypoDescender + os2->sTypoLineGap;
			font->extlead = std::max(0.0, typo_height - font->cell_height);
		}
	}
	else {
		font->descent = -face->descender;
		font->cell_height = (double)face->ascender - face->descender;
		if (font->cell_height <= 0)
			font->cell_height = face->units_per_EM;
		font->extlead = std::max(0.0, face->height - font->cell_height);
	}

	unsigned int upem = face->units_per_EM;
	FT_Done_Face(face);

	hb_blob_t *blob = hb_blob_create_from_file(file.c_str());
	hb_face_t *hb_face = hb_face_create(blob, index);
	hb_blob_destroy(blob);
	font->hb = hb_font_create(hb_face);
	hb_face_destroy(hb_face);
	hb_font_set_scale(font->hb, upem, upem);
	return true;
}

CachedFont *GetFont(std::string const& family, bool bold, bool italic) {
	auto key = std::make_tuple(family, bold, italic);
	auto it = fonts.find(key);
	if (it != fonts.end())
		return it->second.get();

	std::unique_ptr<CachedFont> font;
	std::string file;
	int index = 0;
	if (FindFont(family, bold, italic, &file, &index)) {
		font.reset(new CachedFont);
		if (!ReadMetrics(file, index, font.get()))
			font.reset();
	}
	auto ptr = font.get();
	fonts[key] = std::move(font);
	return ptr;
}

/// Sum of the advances of the shaped text, in font units
double Advance(CachedFont *font, const char *text, int length) {
	static const hb_feature_t features[] = {
		{HB_TAG('k','e','r','n'), 0, 0, (unsigned)-1},
		{HB_TAG('l','i','g','a'), 0, 0, (unsigned)-1},
		{HB_TAG('c','l','i','g'), 0, 0, (unsigned)-1},
	};

	hb_buffer_t *buffer = hb_buffer_create();
	hb_buffer_add_utf8(buffer, text, length, 0, length);
	hb_buffer_guess_segment_properties(buffer);
	hb_shape(font->hb, buffer, features, 3);

	unsigned int count = 0;
	hb_glyph_position_t *positions = hb_buffer_get_glyph_positions(buffer, &count);
	double advance = 0;
	for (unsigned int i = 0; i < count; ++i)
		advance += positions[i].x_advance;
	hb_buffer_destroy(buffer);
	return advance;
}
}

bool FreeTypeTextExtents(std::string const& family, bool bold, bool italic, std::string const& text,
	double fontsize, double spacing, double &width, double &height, double &descent, double &extlead)
{
	std::lock_guard<std::mutex> lock(mutex);

	CachedFont *font = GetFont(family, bold, italic);
	if (!font)
		return false;

	double scale = font->cell_height > 0 ? fontsize / font->cell_height : 1.0;

	width = 0;
	if (spacing != 0) {
		// One character (code point) at a time, each followed by the spacing
		for (size_t i = 0; i < text.size(); ) {
			size_t length = 1;
			auto lead = static_cast<unsigned char>(text[i]);
			if (lead >= 0xF0) length = 4;
			else if (lead >= 0xE0) length = 3;
			else if (lead >= 0xC0) length = 2;
			length = std::min(length, text.size() - i);
			width += Advance(font, text.data() + i, (int)length) * scale + spacing;
			i += length;
		}
	}
	else
		width = Advance(font, text.data(), (int)text.size()) * scale;

	height = font->cell_height * scale;
	descent = font->descent * scale;
	extlead = font->extlead * scale;
	return true;
}
