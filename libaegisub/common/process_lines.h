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

// Internal helper shared by the platform implementations of agi::process

#pragma once

#include <functional>
#include <string>

namespace agi { namespace process { namespace detail {

/// Splits a byte stream into lines on \n, \r\n and lone \r
class LineSplitter {
	std::function<void(std::string const&)> const& on_line;
	std::string line;
	bool last_was_cr = false;

public:
	explicit LineSplitter(std::function<void(std::string const&)> const& on_line) : on_line(on_line) { }

	void Feed(const char *data, size_t len) {
		if (!on_line) return;
		for (size_t i = 0; i < len; ++i) {
			const char c = data[i];
			if (c == '\r') {
				on_line(line);
				line.clear();
				last_was_cr = true;
				continue;
			}
			if (c == '\n') {
				if (!last_was_cr)
					on_line(line);
				line.clear();
			}
			else
				line += c;
			last_was_cr = false;
		}
	}

	void Finish() {
		if (on_line && !line.empty())
			on_line(line);
		line.clear();
	}
};

} } }
