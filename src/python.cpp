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

#include "python.h"

#include "options.h"

#include <libaegisub/fs.h>
#include <libaegisub/path.h>
#include <libaegisub/process.h>

namespace python {
agi::fs::path BundledInterpreter() {
#ifdef _WIN32
	auto path = config::path->Decode("?data/python/python.exe");
	if (agi::fs::FileExists(path))
		return path;
#endif
	return agi::fs::path();
}

agi::fs::path ResolveInterpreter(agi::fs::path const& path) {
	if (!agi::fs::DirectoryExists(path))
		return path;

#ifdef _WIN32
	// venv, then conda environment or installation folder
	for (auto candidate : {"Scripts/python.exe", "python.exe"}) {
#else
	for (auto candidate : {"bin/python3", "bin/python"}) {
#endif
		auto interpreter = path/candidate;
		if (agi::fs::FileExists(interpreter))
			return interpreter.make_preferred();
	}
	return agi::fs::path();
}

agi::fs::path ConfiguredInterpreter() {
	auto configured = OPT_GET("Automation/Python Interpreter")->GetString();
	if (configured.empty())
		return agi::fs::path();
	auto path = config::path->Decode(configured);
	auto interpreter = ResolveInterpreter(path);
	// A folder without an interpreter: keep it, so errors name what was set
	return interpreter.empty() ? path : interpreter;
}

agi::fs::path ScriptInterpreter() {
	auto configured = ConfiguredInterpreter();
	return configured.empty() ? DefaultInterpreter() : configured;
}

agi::fs::path DefaultInterpreter() {
	for (auto name : {"python", "python3"}) {
		auto path = agi::process::Which(name);
		// Without Python installed, Windows puts an alias in WindowsApps which opens the Microsoft Store
		if (!path.empty() && path.string().find("WindowsApps") == std::string::npos)
			return path;
	}

	return BundledInterpreter();
}
}
