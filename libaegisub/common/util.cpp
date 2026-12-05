// Copyright (c) 2013, Thomas Goyne <plorkyeran@aegisub.org>
//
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

#include "libaegisub/util.h"
#include "libaegisub/util_osx.h"

#include <ctime>
#include <unicode/normalizer2.h>
#include <unicode/uchar.h>
#include <unicode/unistr.h>
#include <unicode/utf8.h>

namespace {
const size_t bad_pos = (size_t)-1;
const std::pair<size_t, size_t> bad_match(bad_pos, bad_pos);

/// Fold `str` for loose comparison, optionally case folding it and removing
/// combining marks (e.g. "Não" -> "nao"). If `map` is given, map[i] is set to
/// the byte offset in `str` of the character whose folded form starts at byte
/// i of the result, or bad_pos if byte i is inside a character's folded form.
/// The map has one extra entry for the end of the string.
std::string loose_fold(std::string const& str, bool fold_case, bool fold_diacritics, std::vector<size_t> *map) {
	UErrorCode err = U_ZERO_ERROR;
	const icu::Normalizer2 *nfd = fold_diacritics ? icu::Normalizer2::getNFDInstance(err) : nullptr;
	if (U_FAILURE(err))
		nfd = nullptr;

	std::string out;
	out.reserve(str.size());
	if (map)
		map->clear();

	// Record that the folded form of the character at `offset` starts here.
	// Characters with an empty folded form (removed marks) are overwritten by
	// the next character, so marks stay attached to the preceding character.
	auto mark = [&](size_t offset) {
		if (!map) return;
		map->resize(out.size() + 1, bad_pos);
		map->back() = offset;
	};

	icu::UnicodeString buf, stripped;
	std::string utf8;
	const int32_t len = static_cast<int32_t>(str.size());
	for (int32_t i = 0; i < len; ) {
		const size_t char_start = i;
		UChar32 c;
		U8_NEXT(str.data(), i, len, c);
		mark(char_start);

		if (c < 0) { // invalid UTF-8: keep the bytes as they are
			out.append(str, char_start, i - char_start);
			continue;
		}
		if (c < 0x80) {
			out += static_cast<char>(fold_case && c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
			continue;
		}

		buf.setTo(c);
		if (fold_case)
			buf.foldCase();
		if (nfd) {
			buf = nfd->normalize(buf, err);
			stripped.remove();
			for (int32_t j = 0; j < buf.length(); ) {
				const UChar32 d = buf.char32At(j);
				if (u_charType(d) != U_NON_SPACING_MARK)
					stripped.append(d);
				j += U16_LENGTH(d);
			}
			buf = stripped;
		}

		utf8.clear();
		buf.toUTF8String(utf8);
		out += utf8;
	}
	mark(str.size());

	return out;
}

void parse_blocks(std::vector<std::pair<size_t, size_t>>& blocks, std::string const& str) {
	blocks.clear();

	size_t ovr_start = bad_pos;
	size_t i = 0;
	for (auto const& c : str) {
		if (c == '{' && ovr_start == bad_pos)
			ovr_start = i;
		else if (c == '}' && ovr_start != bad_pos) {
			blocks.emplace_back(ovr_start, i + 1);
			ovr_start = bad_pos;
		}
		++i;
	}
}

} // anonymous namespace

namespace agi { namespace util {

std::string strftime(const char *fmt, const tm *tmptr) {
	if (!tmptr) {
		time_t t = time(nullptr);
		tmptr = localtime(&t);
	}

	char buff[65536];
	::strftime(buff, sizeof buff, fmt, tmptr);
	return buff;
}

std::pair<size_t, size_t> loose_find(std::string const& haystack, std::string const& needle, bool ignore_case, bool ignore_diacritics) {
	if (!ignore_case && !ignore_diacritics) {
		const size_t pos = haystack.find(needle);
		return pos == std::string::npos ? bad_match : std::make_pair(pos, pos + needle.size());
	}

	const auto folded_n = loose_fold(needle, ignore_case, ignore_diacritics, nullptr);
	if (folded_n.empty()) // a needle of only combining marks matches nothing
		return needle.empty() ? std::make_pair<size_t, size_t>(0, 0) : bad_match;

	std::vector<size_t> map;
	const auto folded_hs = loose_fold(haystack, ignore_case, ignore_diacritics, &map);

	// Only accept matches which start and end on character boundaries of the
	// original string (e.g. "s" must not match half of a folded "ß")
	for (size_t pos = 0; (pos = folded_hs.find(folded_n, pos)) != std::string::npos; ++pos) {
		const size_t start = map[pos], end = map[pos + folded_n.size()];
		if (start != bad_pos && end != bad_pos)
			return {start, end};
	}
	return bad_match;
}

std::string tagless_find_helper::strip_tags(std::string const& str, size_t s) {
	parse_blocks(blocks, str);

	std::string out;

	size_t last = s;
	for (auto const& block : blocks) {
		if (block.second <= s) continue;
		if (block.first > last)
			out.append(str.begin() + last, str.begin() + block.first);
		last = block.second;
	}

	if (last < str.size())
		out.append(str.begin() + last, str.end());

	start = s;
	return out;
}

void tagless_find_helper::map_range(size_t &s, size_t &e) {
	s += start;
	e += start;

	// Shift the start and end of the match to be relative to the unstripped
	// match
	for (auto const& block : blocks) {
		// Any blocks before start are irrelevant as they're included in `start`
		if (block.second <= start) continue;
		// Skip over blocks at the very beginning of the match
		// < should only happen if the cursor was within an override block
		// when the user started a search
		if (block.first <= s) {
			size_t len = block.second - std::max(block.first, start);
			s += len;
			e += len;
			continue;
		}

		assert(block.first > s);
		// Blocks after the match are irrelevant
		if (block.first >= e) break;

		// Extend the match to include blocks within the match
		// Note that blocks cannot be partially within the match
		e += block.second - block.first;
	}
}
} // namespace util

#ifndef __APPLE__
namespace osx {
AppNapDisabler::AppNapDisabler(std::string reason) { }
AppNapDisabler::~AppNapDisabler() { }
}
#endif
} // namespace agi
