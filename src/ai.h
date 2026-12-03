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

/// @file ai.h
/// @brief AI features, run by the Python helper automation/ai/aegisub_ai.py
///
/// The helper's packages live in a virtual environment under ?user/ai, which
/// is created and filled on first use of each feature.

#pragma once

#include <libaegisub/cajun/elements.h>
#include <libaegisub/exception.h>
#include <libaegisub/fs_fwd.h>

#include <string>
#include <vector>

namespace agi {
	class AudioProvider;
	class ProgressSink;
}

namespace ai {
DEFINE_EXCEPTION(Error, agi::Exception);

/// Run a command of the helper, showing its progress on ps
/// @return The command's result, or an empty object if it was cancelled
/// @throws ai::Error if the helper failed
json::Object RunHelper(agi::fs::path const& python, std::vector<std::string> args, agi::ProgressSink *ps);

/// Install what a feature of the helper needs, if it isn't yet
/// @return The interpreter of the environment the feature runs in, or an
///         empty path if it was cancelled
agi::fs::path Setup(std::string const& feature, agi::ProgressSink *ps);

/// Separate the vocals of the audio into output (FLAC)
/// @return false if cancelled
bool ExtractVocals(agi::AudioProvider const& audio, agi::fs::path const& output, agi::ProgressSink *ps);
}
