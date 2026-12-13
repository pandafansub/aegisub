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

/// @file speech.h
/// @brief Finding the stretches of speech in audio from its silences
/// @ingroup libaegisub

#pragma once

#include <cstdint>
#include <vector>

namespace agi {
class AudioProvider;
class ProgressSink;

struct SpeechOptions {
	/// Work out the threshold from the noise floor of the audio
	bool auto_threshold = true;
	/// Level under which the audio is silence, in dBFS, when not automatic
	double threshold = -50;
	/// How far above the noise floor the automatic threshold is, in dB
	double auto_margin = 6;
	/// Speech is also split at pauses under the threshold plus this, in dB,
	/// as breath or leftover noise often keeps them over the threshold. 0 to
	/// only split at silences under the threshold.
	double pause_margin = 15;
	/// Shortest silence that separates two stretches of speech, in ms
	int min_silence = 250;
	/// Shortest stretch of speech kept, in ms
	int min_speech = 100;
	/// Longest stretch of speech, in ms; longer ones are split at their
	/// quietest point. 0 for no limit.
	int max_duration = 0;
	/// Time added before and after each stretch, in ms
	int lead_in = 0;
	int lead_out = 0;
};

/// A stretch of speech, in ms, rounded outwards to centiseconds
struct SpeechRange {
	int start;
	int end;
};

/// Levels of the audio, measured once for finding speech in any part of it
struct AudioLevels {
	/// Level of each 10 ms window, in dBFS
	std::vector<float> levels;
	/// Samples in a window
	int64_t window = 0;
	/// Level that 10% of the audio is under, in dBFS
	double noise_floor = 0;
	/// Share of the windows under silence_level, from 0 to 1
	double silent_share = 0;

	/// Level under which the audio of extracted vocals is silence, in dBFS
	static constexpr double silence_level = -50;
	/// Share of silence under which the audio doesn't look like extracted
	/// vocals: music or sound effects leave little of it
	static constexpr double min_vocals_silence = 0.25;

	/// Whether the audio looks like extracted vocals, with silence between the speech
	bool LooksLikeVocals() const { return silent_share >= min_vocals_silence; }
};

/// @brief Measure the levels of the whole audio
/// @param audio Audio to measure, fully decoded
/// @return The levels, with none if cancelled
AudioLevels MeasureLevels(AudioProvider const& audio, ProgressSink *ps = nullptr);

/// @brief Find the stretches of speech between two times
/// @param audio Audio to look in, fully decoded
/// @param levels Its levels, from MeasureLevels
/// @param start, end Times to look between, in ms
/// @param threshold_used If not null, set to the threshold used, in dBFS
/// @return The stretches in order
std::vector<SpeechRange> FindSpeech(AudioProvider const& audio, AudioLevels const& levels,
                                    int start, int end, SpeechOptions const& options,
                                    double *threshold_used = nullptr);
}
