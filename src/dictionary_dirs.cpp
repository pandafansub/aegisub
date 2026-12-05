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

#include "dictionary_dirs.h"

#include "options.h"

#include <libaegisub/fs.h>
#include <libaegisub/path.h>

#include <boost/range/algorithm.hpp>
#include <cstdlib>

std::vector<agi::fs::path> DictionaryDirs() {
	std::vector<agi::fs::path> dirs;
	auto add = [&](agi::fs::path dir) {
		dir = dir.lexically_normal();
		if (!dir.empty() && boost::find(dirs, dir) == dirs.end())
			dirs.push_back(dir);
	};

	add(config::path->Decode(OPT_GET("Path/Dictionary")->GetString()));
	add(config::path->Decode("?data/dictionaries"));
	add(config::path->Decode("?dictionary"));
#if defined(__APPLE__)
	add("/Library/Spelling");
	if (const char *home = getenv("HOME"))
		add(agi::fs::path(home)/"Library/Spelling");
#elif !defined(_WIN32)
	for (const char *dir : {"/usr/share/hunspell", "/usr/share/myspell", "/usr/share/myspell/dicts",
	                        "/usr/local/share/hunspell", "/usr/share/mythes"})
		add(dir);
#endif
	return dirs;
}

agi::fs::path FindDictionary(std::vector<std::string> const& files) {
	for (auto const& dir : DictionaryDirs()) {
		bool found = true;
		for (auto const& file : files)
			found = found && agi::fs::FileExists(dir/file);
		if (found) return dir;
	}
	return {};
}

std::vector<std::string> DictionaryNames(std::string const& prefix, std::string const& extension) {
	std::vector<std::string> files;
	for (auto const& dir : DictionaryDirs())
		agi::fs::DirectoryIterator(dir, prefix + "*" + extension).GetAll(files);

	std::vector<std::string> names;
	for (auto const& file : files) {
		if (file.size() > prefix.size() + extension.size())
			names.push_back(file.substr(prefix.size(), file.size() - prefix.size() - extension.size()));
	}
	boost::sort(names);
	names.erase(unique(begin(names), end(names)), end(names));
	return names;
}
