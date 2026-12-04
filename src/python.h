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

#pragma once

#include <libaegisub/fs_fwd.h>

namespace python {
/// The interpreter shipped with the Windows installer; empty if there is none
agi::fs::path BundledInterpreter();

/// The interpreter of a Python environment: a virtual environment, conda
/// environment or installation folder, or the interpreter itself.
/// Empty if the folder has none.
agi::fs::path ResolveInterpreter(agi::fs::path const& path);

/// The interpreter of the environment set in Preferences > Automation
/// ("Automation/Python Interpreter"); empty if none is set
agi::fs::path ConfiguredInterpreter();

/// python from PATH, else the bundled interpreter; empty if neither was found
agi::fs::path DefaultInterpreter();

/// The interpreter automation scripts run: the configured one if set, else
/// python from PATH, else the bundled one. Empty if none was found.
agi::fs::path ScriptInterpreter();
}
