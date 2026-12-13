// Copyright (c) 2026, Panda Fansub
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
//
// Aegisub Project http://www.aegisub.org/

/// @file audio_timing_split.cpp
/// @brief Advanced split mode: mark the parts of a line to drop, and the rest
///        become lines of their own
/// @ingroup audio_ui

#include "ass_dialogue.h"
#include "ass_file.h"
#include "audio_controller.h"
#include "audio_marker.h"
#include "audio_rendering_style.h"
#include "audio_timing.h"
#include "include/aegisub/context.h"
#include "options.h"
#include "pen.h"
#include "selection_controller.h"
#include "text_selection_controller.h"
#include "utils.h"

#include <libaegisub/make_unique.h>

#include <boost/algorithm/string/trim.hpp>
#include <wx/intl.h>

#include <algorithm>
#include <climits>

std::vector<AssDialogue *> SplitLine(agi::Context *c, AssDialogue *line, std::vector<TimeRange> const& ranges) {
	std::vector<AssDialogue *> lines;
	if (ranges.empty()) return lines;

	std::string text = line->Text;
	std::vector<std::string> texts(ranges.size());
	switch (OPT_GET("Audio/Split Text")->GetInt()) {
	case 1: // Keep in all lines
		std::fill(texts.begin(), texts.end(), text);
		break;
	case 2: // Keep in the first line
		texts[0] = text;
		break;
	default: // Split at the text cursor
		if (ranges.size() == 1)
			texts[0] = text;
		else {
			size_t pos = std::min<size_t>(std::max(0, c->textSelectionController->GetSelectionStart()), text.size());
			texts[0] = boost::trim_right_copy(text.substr(0, pos));
			texts[1] = boost::trim_left_copy(text.substr(pos));
		}
	}

	auto insert_pos = ++c->ass->iterator_to(*line);
	for (size_t i = 0; i < ranges.size(); ++i) {
		AssDialogue *piece = line;
		if (i > 0) {
			piece = new AssDialogue(*line);
			c->ass->Events.insert(insert_pos, *piece);
		}
		piece->Start = ranges[i].begin();
		piece->End = ranges[i].end();
		piece->Text = texts[i];
		lines.push_back(piece);
	}

	c->ass->Commit(_("split"), AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
	return lines;
}

namespace {
/// One edge of a cut, with its foot pointing into the cut
class CutMarker final : public AudioMarker {
	int position = 0;
	CutMarker const *other = nullptr;
	Pen *pen;

public:
	CutMarker(Pen *pen) : pen(pen) { }

	int GetPosition() const override { return position; }
	wxPen GetStyle() const override { return *pen; }
	FeetStyle GetFeet() const override {
		return position < other->position || (position == other->position && this < other) ? Feet_Right : Feet_Left;
	}

	void SetPosition(int new_position) { position = new_position; }
	void Pair(CutMarker const *m) { other = m; }
};

/// A part of the line to drop
struct Cut {
	CutMarker a, b;

	Cut(Pen *pen, int pos) : a(pen), b(pen) {
		a.Pair(&b);
		b.Pair(&a);
		a.SetPosition(pos);
		b.SetPosition(pos);
	}

	int Begin() const { return std::min(a.GetPosition(), b.GetPosition()); }
	int End() const { return std::max(a.GetPosition(), b.GetPosition()); }
};

/// The line's own edges, which do not move in this mode
class LineMarker final : public AudioMarker {
	int position = 0;
	Pen *pen;
	FeetStyle feet;

public:
	LineMarker(Pen *pen, FeetStyle feet) : pen(pen), feet(feet) { }

	int GetPosition() const override { return position; }
	wxPen GetStyle() const override { return *pen; }
	FeetStyle GetFeet() const override { return feet; }

	void SetPosition(int new_position) { position = new_position; }
};

class AudioTimingControllerSplit final : public AudioTimingController {
	agi::Context *c;
	std::vector<agi::signal::Connection> connections;

	Pen start_pen{"Colour/Audio Display/Line boundary Start", "Audio/Line Boundaries Thickness"};
	Pen end_pen{"Colour/Audio Display/Line boundary End", "Audio/Line Boundaries Thickness"};
	Pen cut_pen{"Colour/Audio Display/Split Boundaries", "Audio/Line Boundaries Thickness"};

	AssDialogue *active_line = nullptr;
	LineMarker start_marker{&start_pen, AudioMarker::Feet_Right};
	LineMarker end_marker{&end_pen, AudioMarker::Feet_Left};

	/// Cuts are owned through pointers as the display holds on to the markers
	/// being dragged; overlaps are only merged before the next interaction
	std::vector<std::unique_ptr<Cut>> cuts;

	/// First and last lines made by the latest split, so that moving on
	/// from the first one skips the others
	AssDialogue *first_part = nullptr;
	AssDialogue *last_part = nullptr;
	bool splitting = false;

	AudioMarkerProviderKeyframes keyframes_provider;
	VideoPositionMarkerProvider video_position_provider;

	TimeRange LineRange() const { return TimeRange(start_marker.GetPosition(), end_marker.GetPosition()); }

	/// Drop empty cuts and sort and merge the rest; cuts are always kept
	/// inside the line as they are made and dragged
	void Normalize();

	/// Parts of the line left once the cuts are dropped
	std::vector<TimeRange> Parts() const;

	void Announce() {
		AnnounceUpdatedStyleRanges();
		AnnounceMarkerMoved();
	}

	void OnFileChanged(int type, const AssDialogue *changed);
	void OnActiveLineChanged(AssDialogue *new_line);

public:
	void GetMarkers(TimeRange const& range, AudioMarkerVector &out) const override;
	void GetLabels(TimeRange const&, std::vector<AudioLabel> &) const override { }
	wxString GetWarningMessage() const override { return wxString(); }
	TimeRange GetIdealVisibleTimeRange() const override { return LineRange(); }
	TimeRange GetPrimaryPlaybackRange() const override { return LineRange(); }
	TimeRange GetActiveLineRange() const override { return LineRange(); }
	void GetRenderingStyles(AudioRenderingStyleRanges &ranges) const override;
	void Next(NextMode) override;
	void Prev() override;
	void Commit() override;
	void Revert() override;
	void AddLeadIn() override { }
	void AddLeadOut() override { }
	void ModifyLength(int, bool) override { }
	void ModifyStart(int) override { }
	bool IsNearbyMarker(int ms, int sensitivity, bool) const override;
	std::vector<AudioMarker*> OnLeftClick(int ms, bool, bool, int sensitivity, int) override;
	std::vector<AudioMarker*> OnRightClick(int ms, bool, int, int) override;
	void OnMarkerDrag(std::vector<AudioMarker*> const& markers, int new_position, int snap_range) override;

	AudioTimingControllerSplit(agi::Context *c);
};

AudioTimingControllerSplit::AudioTimingControllerSplit(agi::Context *c)
: c(c)
, keyframes_provider(c, "Audio/Display/Draw/Keyframes in Dialogue Mode")
, video_position_provider(c)
{
	connections.push_back(c->ass->AddCommitListener(&AudioTimingControllerSplit::OnFileChanged, this));
	connections.push_back(c->selectionController->AddActiveLineListener(&AudioTimingControllerSplit::OnActiveLineChanged, this));
	keyframes_provider.AddMarkerMovedListener([=]{ AnnounceMarkerMoved(); });
	video_position_provider.AddMarkerMovedListener([=]{ AnnounceMarkerMoved(); });
	Revert();
}

void AudioTimingControllerSplit::OnFileChanged(int type, const AssDialogue *changed) {
	if ((type & AssFile::COMMIT_DIAG_ADDREM) && !splitting)
		first_part = last_part = nullptr;
	if ((type & (AssFile::COMMIT_DIAG_TIME | AssFile::COMMIT_DIAG_ADDREM)) && (!changed || changed == active_line))
		Revert();
}

void AudioTimingControllerSplit::OnActiveLineChanged(AssDialogue *new_line) {
	if (new_line != first_part)
		first_part = last_part = nullptr;
	Revert();
}

void AudioTimingControllerSplit::Revert() {
	active_line = c->selectionController->GetActiveLine();
	cuts.clear();
	start_marker.SetPosition(active_line ? (int)active_line->Start : 0);
	end_marker.SetPosition(active_line ? (int)active_line->End : 0);
	AnnounceUpdatedPrimaryRange();
	Announce();
}

void AudioTimingControllerSplit::Normalize() {
	cuts.erase(std::remove_if(cuts.begin(), cuts.end(), [](std::unique_ptr<Cut> const& cut) {
		return cut->Begin() == cut->End();
	}), cuts.end());
	std::sort(cuts.begin(), cuts.end(), [](std::unique_ptr<Cut> const& x, std::unique_ptr<Cut> const& y) {
		return x->Begin() < y->Begin();
	});

	std::vector<std::unique_ptr<Cut>> merged;
	for (auto &cut : cuts) {
		if (!merged.empty() && cut->Begin() <= merged.back()->End()) {
			Cut &last = *merged.back();
			int begin = last.Begin(), end = std::max(last.End(), cut->End());
			last.a.SetPosition(begin);
			last.b.SetPosition(end);
		}
		else {
			int begin = cut->Begin(), end = cut->End();
			cut->a.SetPosition(begin);
			cut->b.SetPosition(end);
			merged.push_back(std::move(cut));
		}
	}
	cuts = std::move(merged);
}

std::vector<TimeRange> AudioTimingControllerSplit::Parts() const {
	std::vector<TimeRange> parts;
	int begin = start_marker.GetPosition();
	auto add = [&](int end) {
		if (end - begin >= min_split_length)
			parts.emplace_back(begin, end);
	};
	for (auto const& cut : cuts) {
		add(cut->Begin());
		begin = cut->End();
	}
	add(end_marker.GetPosition());
	return parts;
}

void AudioTimingControllerSplit::GetMarkers(TimeRange const& range, AudioMarkerVector &out) const {
	if (range.contains(start_marker.GetPosition())) out.push_back(&start_marker);
	if (range.contains(end_marker.GetPosition())) out.push_back(&end_marker);
	for (auto const& cut : cuts) {
		if (range.contains(cut->a.GetPosition())) out.push_back(&cut->a);
		if (range.contains(cut->b.GetPosition())) out.push_back(&cut->b);
	}
	keyframes_provider.GetMarkers(range, out);
	video_position_provider.GetMarkers(range, out);
}

void AudioTimingControllerSplit::GetRenderingStyles(AudioRenderingStyleRanges &ranges) const {
	// Styles only ever get stronger where ranges overlap, so mark the parts
	// that are kept rather than the line with the cuts on top of it
	std::vector<std::pair<int, int>> dropped;
	for (auto const& cut : cuts)
		dropped.emplace_back(cut->Begin(), cut->End());
	std::sort(dropped.begin(), dropped.end());

	int begin = start_marker.GetPosition();
	for (auto const& cut : dropped) {
		if (cut.first > begin)
			ranges.AddRange(begin, std::min(cut.first, end_marker.GetPosition()), AudioStyle_Primary);
		begin = std::max(begin, cut.second);
	}
	if (begin < end_marker.GetPosition())
		ranges.AddRange(begin, end_marker.GetPosition(), AudioStyle_Primary);
}

void AudioTimingControllerSplit::Next(NextMode) {
	if (last_part) {
		AssDialogue *line = last_part;
		c->selectionController->SetSelectionAndActive({line}, line);
	}
	c->selectionController->NextLine();
}

void AudioTimingControllerSplit::Prev() {
	c->selectionController->PrevLine();
}

void AudioTimingControllerSplit::Commit() {
	Normalize();
	if (cuts.empty() || !active_line) return;

	auto parts = Parts();
	if (parts.empty()) return;

	splitting = true;
	auto lines = SplitLine(c, active_line, parts);
	splitting = false;
	first_part = lines.front();
	last_part = lines.back();
	c->selectionController->SetSelectionAndActive(Selection(lines.begin(), lines.end()), lines.front());
	Revert();
}

bool AudioTimingControllerSplit::IsNearbyMarker(int ms, int sensitivity, bool) const {
	TimeRange range(ms - sensitivity, ms + sensitivity + 1);
	return std::any_of(cuts.begin(), cuts.end(), [&](std::unique_ptr<Cut> const& cut) {
		return range.contains(cut->a.GetPosition()) || range.contains(cut->b.GetPosition());
	});
}

std::vector<AudioMarker*> AudioTimingControllerSplit::OnLeftClick(int ms, bool, bool, int sensitivity, int) {
	Normalize();

	// Grab the nearest edge of a cut, if there is one in reach
	CutMarker *nearest = nullptr;
	int distance = INT_MAX;
	for (auto &cut : cuts) {
		for (CutMarker *m : {&cut->a, &cut->b}) {
			int d = std::abs(m->GetPosition() - ms);
			if (d <= sensitivity && d < distance) {
				nearest = m;
				distance = d;
			}
		}
	}
	if (nearest) return {nearest};

	// Otherwise start a new cut, if the click is on a part that is kept
	if (ms <= start_marker.GetPosition() || ms >= end_marker.GetPosition())
		return {};
	for (auto const& cut : cuts) {
		if (ms >= cut->Begin() && ms <= cut->End())
			return {};
	}

	cuts.push_back(agi::make_unique<Cut>(&cut_pen, ms));
	Announce();
	return {&cuts.back()->b};
}

std::vector<AudioMarker*> AudioTimingControllerSplit::OnRightClick(int ms, bool, int, int) {
	Normalize();
	auto it = std::find_if(cuts.begin(), cuts.end(), [&](std::unique_ptr<Cut> const& cut) {
		return ms >= cut->Begin() && ms <= cut->End();
	});
	if (it != cuts.end()) {
		cuts.erase(it);
		Announce();
	}
	return {};
}

void AudioTimingControllerSplit::OnMarkerDrag(std::vector<AudioMarker*> const& markers, int new_position, int snap_range) {
	auto marker = static_cast<CutMarker *>(markers.front());

	if (snap_range > 0) {
		int best = new_position, best_distance = snap_range + 1;
		auto check = [&](int pos) {
			int d = std::abs(pos - new_position);
			if (d < best_distance) {
				best = pos;
				best_distance = d;
			}
		};

		AudioMarkerVector snap_markers;
		TimeRange range(new_position - snap_range, new_position + snap_range + 1);
		keyframes_provider.GetMarkers(range, snap_markers);
		video_position_provider.GetMarkers(range, snap_markers);
		for (auto m : snap_markers)
			check(m->GetPosition());
		check(start_marker.GetPosition());
		check(end_marker.GetPosition());
		for (auto const& cut : cuts) {
			for (CutMarker const *m : {&cut->a, &cut->b}) {
				if (m != marker) check(m->GetPosition());
			}
		}
		new_position = best;
	}

	marker->SetPosition(mid(start_marker.GetPosition(), new_position, end_marker.GetPosition()));
	Announce();
}
}

std::unique_ptr<AudioTimingController> CreateSplitTimingController(agi::Context *c) {
	return agi::make_unique<AudioTimingControllerSplit>(c);
}
