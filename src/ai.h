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

#include <libaegisub/exception.h>
#include <libaegisub/fs_fwd.h>

#include <map>
#include <string>
#include <utility>

namespace agi {
	class AudioProvider;
	class ProgressSink;
}

namespace ai {
DEFINE_EXCEPTION(Error, agi::Exception);

/// Separate the vocals of the audio into output (FLAC), installing what the
/// chosen model needs on first use
/// @return false if cancelled
/// @throws ai::Error if the helper failed
bool ExtractVocals(agi::AudioProvider const& audio, agi::fs::path const& output, agi::ProgressSink *ps);

/// Transcribe parts of the audio with the speech-to-text provider chosen in
/// Preferences > AI
/// @param clips id -> (start, end) in milliseconds
/// @param language A BCP-47 code such as "pt-BR", or "auto"
/// @return id -> text of the clips that were transcribed; empty if cancelled
/// @throws ai::Error if the helper failed or no clip could be transcribed
std::map<int, std::string> SpeechToText(agi::AudioProvider const& audio, std::map<int, std::pair<int, int>> const& clips,
	std::string const& language, agi::ProgressSink *ps);
}
