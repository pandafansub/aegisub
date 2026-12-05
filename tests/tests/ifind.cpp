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

#include <libaegisub/util.h>

#include <main.h>

#define IFIND(haystack, needle) \
	std::pair<size_t, size_t> pos; \
	ASSERT_NO_THROW(pos = agi::util::loose_find(haystack, needle, true, false))

#define EXPECT_IFIND(haystack, needle, s, e) \
	do { \
		IFIND(haystack, needle); \
		EXPECT_EQ((size_t)s, pos.first); \
		EXPECT_EQ((size_t)e, pos.second); \
	} while(false)

#define EXPECT_NO_MATCH(haystack, needle) \
	do { \
		IFIND(haystack, needle); \
		EXPECT_EQ((size_t)-1, pos.first); \
		EXPECT_EQ((size_t)-1, pos.second); \
	} while(false)

TEST(lagi_ifind, basic_match) {
	EXPECT_IFIND(" a ", "a", 1, 2);
	EXPECT_IFIND(" a ", "A", 1, 2);
	EXPECT_IFIND(" A ", "a", 1, 2);
	EXPECT_NO_MATCH(" a ", "b");
}

TEST(lagi_ifind, sharp_s_matches_ss) {
	// lowercase
	EXPECT_IFIND(" \xC3\x9F ", "ss", 1, 3);
	EXPECT_IFIND(" ss ", "\xC3\x9F", 1, 3);

	// uppercase
	EXPECT_IFIND(" \xE1\xBA\x9E ", "ss", 1, 4);
	EXPECT_IFIND(" ss ", "\xE1\xBA\x9E", 1, 3);
}

TEST(lagi_ifind, no_partial_match_on_decomposed_character) {
	EXPECT_NO_MATCH("s\xEF\xAC\x86", "ss"); // LATIN SMALL LIGATURE ST
	EXPECT_NO_MATCH("\xEF\xAC\x86t", "tt");
	EXPECT_NO_MATCH(" \xE1\xBA\x9E ", "s");
	EXPECT_NO_MATCH("\xE1\xBA\x9E", "s");
	EXPECT_IFIND(" \xE1\xBA\x9E s ", "s", 5, 6);
	EXPECT_IFIND("s\xE1\xBA\x9E", "ss", 1, 4);
	EXPECT_IFIND("s\xE1\xBA\x9E", "sss", 0, 4);
	EXPECT_IFIND("\xE1\xBA\x9Es", "sss", 0, 4);
	EXPECT_IFIND("\xEF\xAC\x86", "st", 0, 3);
}

TEST(lagi_ifind, correct_index_with_expanded_character_before_match) {
	// U+0587 turns into U+0565 U+0582, all of which are two bytes in UTF-8
	EXPECT_IFIND(" \xD6\x87 a ", "a", 4, 5);
}

TEST(lagi_ifind, correct_index_with_shrunk_character_before_match) {
	// U+FB00 turns into "ff", which is one byte shorter in UTF-8
	EXPECT_IFIND(" \xEF\xAC\x80 a ", "a", 5, 6);
}

#define EXPECT_LOOSE(haystack, needle, ignore_case, s, e) \
	do { \
		auto pos = agi::util::loose_find(haystack, needle, ignore_case, true); \
		EXPECT_EQ((size_t)s, pos.first); \
		EXPECT_EQ((size_t)e, pos.second); \
	} while(false)

TEST(lagi_ifind, ignores_diacritics) {
	EXPECT_LOOSE("n\xC3\xA3o", "nao", true, 0, 4);         // não (NFC)
	EXPECT_LOOSE("na\xCC\x83o", "nao", true, 0, 5);        // não (NFD)
	EXPECT_LOOSE("nao", "n\xC3\xA3o", true, 0, 3);
	EXPECT_LOOSE("x N\xC3\x83O x", "nao", true, 2, 6);     // NÃO
	EXPECT_LOOSE("a\xC3\xA7\xC3\xA3o", "acao", true, 0, 6); // ação
	EXPECT_LOOSE("n\xC3\xA3", "na", true, 0, 3);            // whole ã is selected
	EXPECT_LOOSE("na\xCC\x83", "na", true, 0, 4);           // trailing mark is selected
	EXPECT_LOOSE("\xC3\xA3o", "o", true, 2, 3);
	EXPECT_LOOSE("abc", "\xCC\x83", true, -1, -1);          // needle of only marks
}

TEST(lagi_ifind, ignores_diacritics_in_other_languages) {
	EXPECT_LOOSE("Die Gr\xC3\xB6\xC3\x9F" "e", "GROSSE", true, 4, 11); // Größe: ß folds to ss
	EXPECT_LOOSE("\xD0\x81\xD0\xBB\xD0\xBA\xD0\xB0", "\xD0\xB5\xD0\xBB\xD0\xBA\xD0\xB0", true, 0, 8); // Ёлка, елка
	EXPECT_LOOSE("\xCE\xBA\xCE\xB1\xCE\xBB\xCE\xB7\xCE\xBC\xCE\xAD\xCF\x81\xCE\xB1", "\xCE\xBA\xCE\xB1\xCE\xBB\xCE\xB7\xCE\xBC\xCE\xB5\xCF\x81\xCE\xB1", true, 0, 16); // καλημέρα, καλημερα
	EXPECT_LOOSE("Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t", "tieng viet", true, 0, 14); // Tiếng Việt: two marks on a letter
	EXPECT_LOOSE("\xE4\xB8\xAD\xE6\x96\x87\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", "\xE6\x97\xA5\xE6\x9C\xAC", true, 6, 12); // 中文日本語, 日本
}

TEST(lagi_ifind, diacritics_respect_case) {
	EXPECT_LOOSE("N\xC3\x83O", "nao", false, -1, -1);
	EXPECT_LOOSE("N\xC3\x83O", "NAO", false, 0, 4);
}

TEST(lagi_skip_tags, tag_stripping) {
	agi::util::tagless_find_helper helper;

	EXPECT_EQ("", helper.strip_tags("", 0));
	EXPECT_EQ("", helper.strip_tags("{}", 0));
	EXPECT_EQ("abc", helper.strip_tags("{}abc", 0));
	EXPECT_EQ("abc", helper.strip_tags("a{}bc", 0));
	EXPECT_EQ("abc", helper.strip_tags("abc{}", 0));
	EXPECT_EQ("abc", helper.strip_tags("{}a{}bc{}", 0));
	EXPECT_EQ("rmofmat", helper.strip_tags("{\\i1}rmofmat{\\i}", 0));
	EXPECT_EQ("rm of mat", helper.strip_tags("{\\i1}rm of mat{\\i}", 0));

	EXPECT_EQ("abc", helper.strip_tags("{}abc", 1));
	EXPECT_EQ("abc", helper.strip_tags("{}abc", 2));
	EXPECT_EQ("bc", helper.strip_tags("{}abc", 3));
	EXPECT_EQ("c", helper.strip_tags("{}abc", 4));
}

static void test_range_map(const char *str, size_t start, size_t& s, size_t& e) {
	agi::util::tagless_find_helper helper;
	helper.strip_tags(str, start);
	helper.map_range(s, e);
}

#define EXPECT_RANGE(str, start, match_start, match_end, result_start, result_end) \
	do { \
		size_t s = match_start, e = match_end; \
		test_range_map(str, start, s, e); \
		EXPECT_EQ(result_start, s); \
		EXPECT_EQ(result_end, e); \
	} while (0)

TEST(lagi_skip_tags, range_mapping) {
	EXPECT_RANGE("", 0, 0, 0, 0, 0);
	EXPECT_RANGE("a", 0, 0, 1, 0, 1);
	EXPECT_RANGE("{}a", 0, 0, 1, 2, 3);
	EXPECT_RANGE("{cc}ab", 0, 1, 2, 5, 6);
	EXPECT_RANGE("{cc}ab{cc}b", 0, 1, 2, 5, 6);
	EXPECT_RANGE("{cc}ab{cc}b", 0, 1, 3, 5, 11);
	EXPECT_RANGE("{\\i1}rmofmat{\\i}", 0, 4, 7, 9, 12);
	EXPECT_RANGE("{\\i1}rm of mat{\\i}", 0, 6, 9, 11, 14);

	EXPECT_RANGE("{cc}ab{cc}b", 3, 1, 3, 5, 11);
	EXPECT_RANGE("{cc}ab{cc}b", 4, 1, 3, 5, 11);
	EXPECT_RANGE("{cc}ab{cc}b", 5, 0, 2, 5, 11);
}
