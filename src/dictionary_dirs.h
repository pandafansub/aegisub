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

/// @file dictionary_dirs.h
/// @brief Folders with spell checker and thesaurus dictionaries

#pragma once

#include <libaegisub/fs_fwd.h>

#include <string>
#include <vector>

/// In order of precedence: the folder set in the preferences, Aegisub's own
/// and the system's
std::vector<agi::fs::path> DictionaryDirs();

/// The first folder with all of the files
/// @return Empty if there is none
agi::fs::path FindDictionary(std::vector<std::string> const& files);

/// Names of the files matching the pattern in any of the folders, without
/// the prefix and the extension
std::vector<std::string> DictionaryNames(std::string const& prefix, std::string const& extension);
