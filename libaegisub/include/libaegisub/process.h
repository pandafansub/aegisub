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

/// @file process.h
/// @brief Run external programs and capture their output
/// @ingroup libaegisub

#pragma once

#include <libaegisub/exception.h>
#include <libaegisub/fs_fwd.h>

#include <boost/filesystem/path.hpp>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace agi { namespace process {

DEFINE_EXCEPTION(ProcessError, Exception);

struct Options {
	/// The program followed by its arguments, in UTF-8. Arguments are passed
	/// as-is, without going through a shell. A program without a directory
	/// is searched for in PATH.
	std::vector<std::string> args;
	/// Working directory; empty to inherit the current one
	fs::path cwd;
	/// Environment variables to set on top of the inherited environment
	std::vector<std::pair<std::string, std::string>> env;
	/// Written to the program's standard input, which is then closed
	std::string input;
	/// Called on the calling thread with each line of standard output, without
	/// the line ending. A lone carriage return also ends a line, so progress
	/// bars that redraw themselves are reported as they update.
	std::function<void(std::string const&)> on_line;
	/// Polled on the calling thread while the program runs; returning true
	/// kills the program and everything it started
	std::function<bool()> cancelled;
};

struct Result {
	int exit_code = -1;
	std::string out; ///< Everything written to standard output
	std::string err; ///< Everything written to standard error
	bool cancelled = false;
};

/// Run a program to completion without showing a console window
/// @throws ProcessError if the program could not be found or started
Result Run(Options const& opts);

/// Find a program the way Run does (PATH, and PATHEXT on Windows)
/// @return Full path, or an empty path if it was not found
fs::path Which(std::string const& program);

} }
