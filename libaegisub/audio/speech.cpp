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

/// @file speech.cpp
/// @brief Finding the stretches of speech in audio from its silences
/// @ingroup libaegisub

#include "libaegisub/audio/speech.h"

#include "libaegisub/audio/provider.h"
#include "libaegisub/background_runner.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace {
/// Level given to digital silence, in dBFS
constexpr double silence_db = -120;
/// Lowest automatic threshold, in dBFS: quieter than this, what is left in
/// separated vocals is artefacts, not speech
constexpr double min_auto_threshold = -60;

double ToDb(double rms) {
	return rms > 0 ? std::max(silence_db, 20 * std::log10(rms / 32768.)) : silence_db;
}

/// Windows [begin, end) with speech
struct Run {
	int64_t begin;
	int64_t end;
	/// Whether the edge is where a longer stretch was split, with speech on
	/// both sides, rather than at a silence
	bool split_begin = false;
	bool split_end = false;
};

/// Split runs longer than max_windows at their quietest window, keeping
/// both parts at least min_windows long when possible
void Split(std::vector<float> const& levels, Run run, int64_t max_windows, int64_t min_windows, std::vector<Run> &out) {
	if (run.end - run.begin <= max_windows) {
		out.push_back(run);
		return;
	}

	int64_t from = run.begin + min_windows, to = run.end - min_windows;
	if (from >= to) {
		from = run.begin + 1;
		to = run.end - 1;
	}
	auto quietest = std::min_element(levels.begin() + from, levels.begin() + to) - levels.begin();
	Split(levels, {run.begin, quietest, run.split_begin, true}, max_windows, min_windows, out);
	Split(levels, {quietest, run.end, true, run.split_end}, max_windows, min_windows, out);
}

/// Split a stretch of speech at its pauses: at least min_pause windows under
/// pause_threshold, with audio over it on both sides, and where neither side
/// would be shorter than min_speech windows. The parts on either side keep
/// what is still over threshold, up to the middle of the pause.
void SplitAtPauses(std::vector<float> const& levels, Run const& run, double threshold, double pause_threshold,
                   int64_t min_pause, int64_t min_speech, std::vector<Run> &out) {
	// The current part, and where it gets over pause_threshold
	Run part = run;
	int64_t loud_begin = run.begin;
	int64_t last_loud = -1;
	for (int64_t w = run.begin; w < run.end; ++w) {
		if (levels[w] < pause_threshold) continue;
		if (last_loud >= 0 && w - last_loud - 1 >= min_pause && last_loud + 1 - loud_begin >= min_speech) {
			// A pause that never gets under threshold is cut in the middle,
			// as a split is
			const int64_t middle = (last_loud + 1 + w) / 2;
			part.end = last_loud + 1;
			while (part.end < middle && levels[part.end] >= threshold) ++part.end;
			part.split_end = part.end == middle;
			out.push_back(part);

			part = run;
			part.begin = loud_begin = w;
			while (part.begin > middle && levels[part.begin - 1] >= threshold) --part.begin;
			part.split_begin = part.begin == middle;
		}
		last_loud = w;
	}

	// A short end goes back to the part before it
	if (loud_begin != run.begin && run.end - loud_begin < min_speech) {
		out.back().end = run.end;
		out.back().split_end = run.split_end;
	}
	else
		out.push_back(part);
}
}

namespace agi {
AudioLevels MeasureLevels(AudioProvider const& audio, ProgressSink *ps) {
	AudioLevels result;
	const int64_t rate = audio.GetSampleRate();
	const int64_t total = audio.GetNumSamples();
	if (rate <= 0 || total <= 0) return result;

	const int64_t window = std::max<int64_t>(1, rate / 100);
	std::vector<float> levels((total + window - 1) / window);
	const int64_t block = window * 100;
	std::vector<int16_t> buf(block);
	for (int64_t pos = 0; pos < total; pos += block) {
		if (ps) {
			if (ps->IsCancelled()) return result;
			ps->SetProgress(pos, total);
		}
		const int64_t count = std::min(block, total - pos);
		audio.GetInt16MonoAudio(buf.data(), pos, count);
		for (int64_t w = 0; w * window < count; ++w) {
			const int64_t n = std::min(window, count - w * window);
			double sum = 0;
			for (int64_t i = w * window; i < w * window + n; ++i)
				sum += double(buf[i]) * buf[i];
			levels[pos / window + w] = (float)ToDb(std::sqrt(sum / n));
		}
	}

	std::vector<float> sorted(levels);
	auto nth = sorted.begin() + sorted.size() / 10;
	std::nth_element(sorted.begin(), nth, sorted.end());
	result.noise_floor = *nth;
	result.silent_share = double(std::count_if(levels.begin(), levels.end(),
		[](float l) { return l < AudioLevels::silence_level; })) / levels.size();
	result.window = window;
	result.levels = std::move(levels);
	return result;
}

std::vector<SpeechRange> FindSpeech(AudioProvider const& audio, AudioLevels const& measured,
                                    int start, int end, SpeechOptions const& options,
                                    double *threshold_used) {
	const int64_t rate = audio.GetSampleRate();
	const int64_t total = audio.GetNumSamples();
	auto const& levels = measured.levels;
	const int64_t window = measured.window;
	if (rate <= 0 || total <= 0 || end <= start || levels.empty()) return {};

	double threshold = options.auto_threshold
		? std::max(min_auto_threshold, measured.noise_floor + options.auto_margin)
		: options.threshold;
	if (threshold_used) *threshold_used = threshold;

	const int64_t first_sample = std::max<int64_t>(0, int64_t(start) * rate / 1000);
	const int64_t last_sample = std::min(total, (int64_t(end) * rate + 999) / 1000);
	if (first_sample >= last_sample) return {};
	const int64_t first_window = first_sample / window;
	const int64_t last_window = (last_sample + window - 1) / window;

	// Windows above the threshold, joined across short silences
	const int64_t min_silence = std::max<int64_t>(1, (options.min_silence + 9) / 10);
	std::vector<Run> runs;
	for (int64_t w = first_window; w < last_window; ++w) {
		if (levels[w] < threshold) continue;
		if (!runs.empty() && w - runs.back().end < min_silence)
			runs.back().end = w + 1;
		else
			runs.push_back({w, w + 1});
	}

	const int64_t min_speech = std::max<int64_t>(1, (options.min_speech + 9) / 10);
	runs.erase(std::remove_if(runs.begin(), runs.end(), [&](Run const& r) {
		return r.end - r.begin < min_speech;
	}), runs.end());

	if (options.pause_margin > 0) {
		std::vector<Run> split;
		for (auto const& run : runs)
			SplitAtPauses(levels, run, threshold, threshold + options.pause_margin, min_silence, min_speech, split);
		runs = std::move(split);
	}

	if (options.max_duration > 0) {
		std::vector<Run> split;
		const int64_t max_windows = std::max<int64_t>(min_speech * 2, options.max_duration / 10);
		for (auto const& run : runs)
			Split(levels, run, max_windows, min_speech, split);
		runs = std::move(split);
	}

	// Edges to the sample: within the first and last 1 ms whose level
	// reaches the threshold, near the 10 ms edge, the first and last sample
	// that does, which such a stretch always has
	const int64_t span = std::max<int64_t>(1, rate / 1000);
	const double min_amplitude = 32768. * std::pow(10., threshold / 20.);
	const double min_sum = min_amplitude * min_amplitude * span;
	auto loud = [&](int16_t x) { return std::abs(int(x)) >= min_amplitude; };
	std::vector<int16_t> buf;
	auto find_edge = [&](int64_t edge, bool is_start) -> int64_t {
		const int64_t from = std::max(first_sample, edge - window - span);
		const int64_t to = std::min(last_sample, edge + window + span);
		if (to - from < span) return edge;
		buf.resize(to - from);
		audio.GetInt16MonoAudio(buf.data(), from, to - from);

		// Sum of squares of [i, i + span) for each i, kept running
		std::vector<double> sums(buf.size() - span + 1);
		double sum = 0;
		for (int64_t i = 0; i < span; ++i)
			sum += double(buf[i]) * buf[i];
		sums[0] = sum;
		for (size_t i = 1; i < sums.size(); ++i) {
			sum += double(buf[i + span - 1]) * buf[i + span - 1] - double(buf[i - 1]) * buf[i - 1];
			sums[i] = sum;
		}

		auto reaches = [&](double sum) { return sum >= min_sum; };
		if (is_start) {
			auto it = std::find_if(sums.begin(), sums.end(), reaches);
			if (it == sums.end()) return edge;
			int64_t i = it - sums.begin();
			return from + (std::find_if(&buf[i], &buf[i] + span, loud) - buf.data());
		}
		auto it = std::find_if(sums.rbegin(), sums.rend(), reaches);
		if (it == sums.rend()) return edge;
		int64_t i = sums.rend() - it - 1;
		for (int64_t j = i + span; j-- > i; )
			if (loud(buf[j])) return from + j + 1;
		return edge;
	};

	std::vector<SpeechRange> result;
	for (auto const& run : runs) {
		int64_t s = std::max(first_sample, run.begin * window);
		int64_t e = std::min(last_sample, run.end * window);
		if (!run.split_begin) s = find_edge(s, true);
		if (!run.split_end) e = find_edge(e, false);

		// To ms, then outwards to centiseconds, the precision of ASS
		int64_t start_ms = s * 1000 / rate - options.lead_in;
		int64_t end_ms = (e * 1000 + rate - 1) / rate + options.lead_out;
		start_ms = std::max<int64_t>(start, start_ms) / 10 * 10;
		end_ms = (std::min<int64_t>(end, end_ms) + 9) / 10 * 10;
		if (!result.empty())
			start_ms = std::max<int64_t>(start_ms, result.back().end);
		if (end_ms > start_ms)
			result.push_back({int(start_ms), int(end_ms)});
	}
	return result;
}
}
