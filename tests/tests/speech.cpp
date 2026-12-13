// Copyright (c) 2014, Thomas Goyne <plorkyeran@aegisub.org>
//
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

#include <main.h>

#include <libaegisub/audio/provider.h>
#include <libaegisub/audio/speech.h>

#include <cmath>
#include <vector>

namespace {
/// 16-bit mono audio at 48 kHz: faint noise, with tones over given ranges
struct SpeechAudio : agi::AudioProvider {
	struct Tone {
		int64_t begin, end; // samples
		int amplitude;
	};
	std::vector<Tone> tones;

	explicit SpeechAudio(int seconds) {
		channels = 1;
		sample_rate = 48000;
		bytes_per_sample = 2;
		float_samples = false;
		num_samples = decoded_samples = int64_t(seconds) * sample_rate;
	}

	/// A tone from begin to end, in ms (fractions allowed)
	SpeechAudio& Add(double begin, double end, int amplitude = 8000) {
		tones.push_back({int64_t(begin * 48), int64_t(end * 48), amplitude});
		return *this;
	}

	void FillBuffer(void *buf, int64_t start, int64_t count) const override {
		auto out = static_cast<int16_t *>(buf);
		for (int64_t i = start; i < start + count; ++i) {
			// Noise of about -70 dBFS, the same for a sample whatever the call
			uint32_t x = uint32_t(i) * 2654435761u;
			int value = int(x >> 27) - 16;
			for (auto const& t : tones) {
				if (i >= t.begin && i < t.end)
					value = int(t.amplitude * std::sin(2 * 3.14159265358979 * 440 * (i - t.begin) / 48000.));
			}
			*out++ = (int16_t)value;
		}
	}
};

std::vector<agi::SpeechRange> Find(SpeechAudio const& audio, int start, int end,
                                   agi::SpeechOptions const& options, double *used = nullptr) {
	return agi::FindSpeech(audio, agi::MeasureLevels(audio), start, end, options, used);
}
}

TEST(lagi_speech, finds_edges_rounded_outwards) {
	SpeechAudio audio(5);
	audio.Add(1005, 1804.5).Add(2603.3, 3401.7);

	auto ranges = Find(audio, 0, 5000, agi::SpeechOptions());
	ASSERT_EQ(2u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(1810, ranges[0].end);
	EXPECT_EQ(2600, ranges[1].start);
	EXPECT_EQ(3410, ranges[1].end);
}

TEST(lagi_speech, edges_to_the_sample) {
	SpeechAudio audio(5);
	audio.Add(1000, 1800);

	auto ranges = Find(audio, 0, 5000, agi::SpeechOptions());
	ASSERT_EQ(1u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(1800, ranges[0].end);
}

TEST(lagi_speech, joins_across_short_silences) {
	SpeechAudio audio(5);
	audio.Add(1005, 1505).Add(1605, 2105);

	agi::SpeechOptions opt;
	opt.min_silence = 250;
	auto ranges = Find(audio, 0, 5000, opt);
	ASSERT_EQ(1u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(2110, ranges[0].end);

	opt.min_silence = 50;
	ranges = Find(audio, 0, 5000, opt);
	ASSERT_EQ(2u, ranges.size());
	EXPECT_EQ(1510, ranges[0].end);
	EXPECT_EQ(1600, ranges[1].start);
}

TEST(lagi_speech, drops_short_sounds) {
	SpeechAudio audio(5);
	audio.Add(1005, 1045).Add(2005, 2505);

	auto ranges = Find(audio, 0, 5000, agi::SpeechOptions());
	ASSERT_EQ(1u, ranges.size());
	EXPECT_EQ(2000, ranges[0].start);
}

TEST(lagi_speech, splits_long_speech_at_its_quietest_point) {
	SpeechAudio audio(8);
	audio.Add(1005, 2500).Add(2500, 2560, 1000).Add(2560, 4005);

	agi::SpeechOptions opt;
	opt.max_duration = 2000;
	auto ranges = Find(audio, 0, 8000, opt);
	ASSERT_EQ(2u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(4010, ranges[1].end);
	// One after the other, at the quiet part
	EXPECT_EQ(ranges[0].end, ranges[1].start);
	EXPECT_GE(ranges[0].end, 2500);
	EXPECT_LE(ranges[0].end, 2560);
}

TEST(lagi_speech, manual_threshold) {
	SpeechAudio audio(5);
	audio.Add(1005, 1505, 30).Add(2005, 2505);

	agi::SpeechOptions opt;
	opt.auto_threshold = false;
	opt.threshold = -40;
	double used = 0;
	auto ranges = Find(audio, 0, 5000, opt, &used);
	EXPECT_EQ(-40, used);
	ASSERT_EQ(1u, ranges.size());
	EXPECT_EQ(2000, ranges[0].start);
}

TEST(lagi_speech, only_within_the_given_times) {
	SpeechAudio audio(5);
	audio.Add(1005, 1505).Add(2005, 2505).Add(3005, 3505);

	auto ranges = Find(audio, 1800, 3200, agi::SpeechOptions());
	ASSERT_EQ(2u, ranges.size());
	EXPECT_EQ(2000, ranges[0].start);
	EXPECT_EQ(2510, ranges[0].end);
	EXPECT_EQ(3000, ranges[1].start);
	EXPECT_EQ(3200, ranges[1].end);
}

TEST(lagi_speech, lead_in_and_out) {
	SpeechAudio audio(5);
	audio.Add(1005, 1505);

	agi::SpeechOptions opt;
	opt.lead_in = 100;
	opt.lead_out = 200;
	auto ranges = Find(audio, 0, 5000, opt);
	ASSERT_EQ(1u, ranges.size());
	EXPECT_EQ(900, ranges[0].start);
	EXPECT_EQ(1710, ranges[0].end);
}

TEST(lagi_speech, nothing_in_silence) {
	SpeechAudio audio(5);
	EXPECT_TRUE(Find(audio, 0, 5000, agi::SpeechOptions()).empty());
}

TEST(lagi_speech, vocals_have_silence_between_speech) {
	SpeechAudio vocals(10);
	vocals.Add(1000, 3000).Add(4000, 6000);
	auto levels = agi::MeasureLevels(vocals);
	EXPECT_TRUE(levels.LooksLikeVocals());
	EXPECT_LT(levels.noise_floor, -60);
	EXPECT_NEAR(0.6, levels.silent_share, 0.01);

	SpeechAudio music(10);
	music.Add(0, 9500, 3000);
	levels = agi::MeasureLevels(music);
	EXPECT_FALSE(levels.LooksLikeVocals());
	EXPECT_NEAR(0.05, levels.silent_share, 0.01);
}

TEST(lagi_speech, splits_at_pauses_over_the_threshold) {
	// Between two sentences, soft ends of about -53 dBFS, over the -60
	// threshold but under the -45 the pause margin gives, and a silence too
	// short to split them on its own
	SpeechAudio audio(5);
	audio.Add(1000, 2000).Add(2000, 2100, 100).Add(2300, 2400, 100).Add(2400, 3400);

	auto ranges = Find(audio, 0, 5000, agi::SpeechOptions());
	ASSERT_EQ(2u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(2100, ranges[0].end);
	EXPECT_EQ(2300, ranges[1].start);
	EXPECT_EQ(3400, ranges[1].end);

	agi::SpeechOptions opt;
	opt.pause_margin = 0;
	ranges = Find(audio, 0, 5000, opt);
	ASSERT_EQ(1u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(3400, ranges[0].end);
}

TEST(lagi_speech, keeps_short_pauses_and_soft_speech) {
	SpeechAudio audio(8);
	// Pause shorter than the shortest silence
	audio.Add(1000, 2000).Add(2000, 2200, 100).Add(2200, 3000);
	// Soft speech on its own, and a soft end
	audio.Add(4000, 5000, 100);
	audio.Add(6000, 7000).Add(7000, 7500, 100);

	auto ranges = Find(audio, 0, 8000, agi::SpeechOptions());
	ASSERT_EQ(3u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(3000, ranges[0].end);
	EXPECT_EQ(4000, ranges[1].start);
	EXPECT_EQ(5000, ranges[1].end);
	EXPECT_EQ(6000, ranges[2].start);
	EXPECT_EQ(7500, ranges[2].end);
}

TEST(lagi_speech, splits_in_the_middle_of_pauses_over_the_threshold) {
	SpeechAudio audio(5);
	audio.Add(1000, 2000).Add(2000, 2400, 100).Add(2400, 3400);

	auto ranges = Find(audio, 0, 5000, agi::SpeechOptions());
	ASSERT_EQ(2u, ranges.size());
	EXPECT_EQ(2200, ranges[0].end);
	EXPECT_EQ(2200, ranges[1].start);
}

TEST(lagi_speech, does_not_split_off_short_pieces) {
	// The sound after the pause is shorter than the shortest line
	SpeechAudio audio(5);
	audio.Add(1000, 2000).Add(2000, 2400, 100).Add(2400, 2460);

	auto ranges = Find(audio, 0, 5000, agi::SpeechOptions());
	ASSERT_EQ(1u, ranges.size());
	EXPECT_EQ(1000, ranges[0].start);
	EXPECT_EQ(2460, ranges[0].end);
}
