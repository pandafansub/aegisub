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

#include <libaegisub/exception.h>
#include <libaegisub/fs_fwd.h>

namespace agi { class ProgressSink; }

namespace python {
DEFINE_EXCEPTION(Error, agi::Exception);

/// Aegisub's own Python: on Windows the one installed with it, elsewhere
/// downloaded into the user folder the first time it is needed
/// @param ps For the download's progress and cancellation; may be null
/// @return Empty if the download was cancelled
/// @throws Error
agi::fs::path Interpreter(agi::ProgressSink *ps);

/// The environment automation scripts run in, made from Interpreter() in the
/// user folder, so that they can install packages into it
/// @return Empty if cancelled
/// @throws Error
agi::fs::path ScriptsInterpreter(agi::ProgressSink *ps);
}
