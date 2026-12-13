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

/// @file dialog_auto_timer.cpp
/// @brief Creating lines for the stretches of speech in the audio
/// @ingroup tools_ui

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "compat.h"
#include "dialog_progress.h"
#include "dialogs.h"
#include "format.h"
#include "include/aegisub/context.h"
#include "options.h"
#include "project.h"
#include "selection_controller.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/audio/speech.h>
#include <libaegisub/util.h>

#include <algorithm>
#include <climits>
#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/radiobox.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>

namespace {
/// Ask for the options, which are kept for the next time
/// @return false if cancelled
bool ChooseOptions(wxWindow *parent, bool has_selection, agi::SpeechOptions &options, bool &selected_only) {
	wxDialog d(parent, -1, _("Auto Timer"));
	auto grid = new wxFlexGridSizer(2, d.FromDIP(5), d.FromDIP(10));

	auto add_spin = [&](wxString const& label, const char *opt, int min, int max) {
		grid->Add(new wxStaticText(&d, -1, label), wxSizerFlags().CenterVertical());
		auto spin = new wxSpinCtrl(&d, -1, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
			min, max, (int)OPT_GET(opt)->GetInt());
		grid->Add(spin, wxSizerFlags().Expand());
		return spin;
	};
	auto add_double = [&](wxString const& label, const char *opt, double min, double max) {
		grid->Add(new wxStaticText(&d, -1, label), wxSizerFlags().CenterVertical());
		auto spin = new wxSpinCtrlDouble(&d, -1, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
			min, max, OPT_GET(opt)->GetDouble(), 1);
		grid->Add(spin, wxSizerFlags().Expand());
		return spin;
	};

	auto auto_threshold = new wxCheckBox(&d, -1, _("Automatic silence threshold"));
	auto_threshold->SetValue(OPT_GET("Tool/Auto Timer/Auto Threshold")->GetBool());
	grid->Add(auto_threshold, wxSizerFlags().CenterVertical());
	grid->AddSpacer(0);
	auto margin = add_double(_("Above the noise floor by (dB)"), "Tool/Auto Timer/Auto Margin", 0, 40);
	auto threshold = add_double(_("Silence threshold (dBFS)"), "Tool/Auto Timer/Threshold", -100, 0);
	auto pause_margin = add_double(_("Split at pauses under the threshold + (dB, 0 for none)"), "Tool/Auto Timer/Pause Margin", 0, 40);
	auto min_silence = add_spin(_("Shortest silence between lines (ms)"), "Tool/Auto Timer/Min Silence", 10, 10000);
	auto min_speech = add_spin(_("Shortest line (ms)"), "Tool/Auto Timer/Min Speech", 10, 10000);
	auto max_duration = add_spin(_("Longest line (ms, 0 for no limit)"), "Tool/Auto Timer/Max Duration", 0, 600000);
	auto lead_in = add_spin(_("Lead-in (ms)"), "Tool/Auto Timer/Lead In", 0, 10000);
	auto lead_out = add_spin(_("Lead-out (ms)"), "Tool/Auto Timer/Lead Out", 0, 10000);

	auto update = [=] {
		margin->Enable(auto_threshold->GetValue());
		threshold->Enable(!auto_threshold->GetValue());
	};
	auto_threshold->Bind(wxEVT_CHECKBOX, [=](wxCommandEvent&) { update(); });
	update();

	wxString scopes[] = { _("Whole audio"), _("From the first to the last selected line") };
	auto scope = new wxRadioBox(&d, -1, _("Look in"), wxDefaultPosition, wxDefaultSize, 2, scopes, 1);
	scope->Enable(1, has_selection);
	scope->SetSelection(has_selection && OPT_GET("Tool/Auto Timer/Selected Lines Only")->GetBool() ? 1 : 0);

	auto sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(grid, wxSizerFlags().Expand().Border());
	sizer->Add(scope, wxSizerFlags().Expand().Border());
	sizer->Add(d.CreateStdDialogButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Right().Border());
	d.SetSizerAndFit(sizer);
	d.CenterOnParent();

	if (d.ShowModal() != wxID_OK)
		return false;

	OPT_SET("Tool/Auto Timer/Auto Threshold")->SetBool(options.auto_threshold = auto_threshold->GetValue());
	OPT_SET("Tool/Auto Timer/Auto Margin")->SetDouble(options.auto_margin = margin->GetValue());
	OPT_SET("Tool/Auto Timer/Threshold")->SetDouble(options.threshold = threshold->GetValue());
	OPT_SET("Tool/Auto Timer/Pause Margin")->SetDouble(options.pause_margin = pause_margin->GetValue());
	OPT_SET("Tool/Auto Timer/Min Silence")->SetInt(options.min_silence = min_silence->GetValue());
	OPT_SET("Tool/Auto Timer/Min Speech")->SetInt(options.min_speech = min_speech->GetValue());
	OPT_SET("Tool/Auto Timer/Max Duration")->SetInt(options.max_duration = max_duration->GetValue());
	OPT_SET("Tool/Auto Timer/Lead In")->SetInt(options.lead_in = lead_in->GetValue());
	OPT_SET("Tool/Auto Timer/Lead Out")->SetInt(options.lead_out = lead_out->GetValue());
	selected_only = scope->GetSelection() == 1;
	if (has_selection)
		OPT_SET("Tool/Auto Timer/Selected Lines Only")->SetBool(selected_only);
	return true;
}
}

void ShowAutoTimerDialog(agi::Context *c) {
	auto audio = c->project->AudioProvider();
	if (!audio) return;

	auto const& selection = c->selectionController->GetSelectedSet();
	agi::SpeechOptions options;
	bool selected_only = false;
	if (!ChooseOptions(c->parent, !selection.empty(), options, selected_only))
		return;

	int start = 0;
	int end = int(audio->GetNumSamples() * 1000 / audio->GetSampleRate()) + 1;
	if (selected_only) {
		start = INT_MAX;
		end = 0;
		for (auto line : selection) {
			start = std::min<int>(start, line->Start);
			end = std::max<int>(end, line->End);
		}
	}

	agi::AudioLevels levels;
	DialogProgress progress(c->parent, _("Auto Timer"));
	progress.Run([&](agi::ProgressSink *ps) {
		// The audio is still being read into the cache when it was opened
		// not long ago, and what isn't read yet would look like silence
		ps->SetMessage(from_wx(_("Reading the audio...")));
		while (audio->GetDecodedSamples() < audio->GetNumSamples()) {
			if (ps->IsCancelled()) return;
			ps->SetProgress(audio->GetDecodedSamples(), audio->GetNumSamples());
			agi::util::sleep_for(100);
		}

		ps->SetMessage(from_wx(_("Measuring the audio...")));
		levels = agi::MeasureLevels(*audio, ps);
	});
	if (levels.levels.empty()) return;

	if (!levels.LooksLikeVocals()) {
		int answer = wxMessageBox(_("This audio seems to have music or sound effects. The Auto Timer finds speech from the silences between it, so it works best on extracted vocals, and the lines may be timed wrong.\n\nTime it anyway?"),
			_("Auto Timer"), wxYES_NO | wxICON_EXCLAMATION, c->parent);
		if (answer != wxYES) return;
	}

	double threshold = 0;
	auto ranges = agi::FindSpeech(*audio, levels, start, end, options, &threshold);

	if (ranges.empty()) {
		wxMessageBox(fmt_tl("No speech found above %.1f dBFS.", threshold), _("Auto Timer"), wxOK | wxICON_INFORMATION, c->parent);
		return;
	}

	std::string style = c->ass->Styles.empty() ? "Default" : c->ass->Styles.front().name;
	auto insert_at = c->ass->Events.begin();
	Selection new_selection;
	AssDialogue *first = nullptr;
	for (auto const& range : ranges) {
		auto line = new AssDialogue;
		line->Start = range.start;
		line->End = range.end;
		line->Style = style;
		c->ass->Events.insert(insert_at, *line);
		new_selection.insert(line);
		if (!first) first = line;
	}

	c->ass->Commit(_("auto timer"), AssFile::COMMIT_DIAG_ADDREM);
	c->selectionController->SetSelectionAndActive(std::move(new_selection), first);
}
