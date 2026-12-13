// Copyright (c) 2005-2010, Niels Martin Hansen
// Copyright (c) 2005-2010, Rodrigo Braz Monteiro
// Copyright (c) 2010, Amar Takhar
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//   * Redistributions of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//   * Neither the name of the Aegisub Group nor the names of its contributors
//     may be used to endorse or promote products derived from this software
//     without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

#include "command.h"

#include "../ai.h"
#include "../ass_dialogue.h"
#include "../ass_file.h"
#include "../async_video_provider.h"
#include "../audio_box.h"
#include "../audio_controller.h"
#include "../audio_karaoke.h"
#include "../audio_timing.h"
#include "../compat.h"
#include "../dialog_progress.h"
#include "../dialogs.h"
#include "../format.h"
#include "../include/aegisub/context.h"
#include "../libresrc/libresrc.h"
#include "../options.h"
#include "../project.h"
#include "../selection_controller.h"
#include "../utils.h"
#include "../video_controller.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/fs.h>
#include <libaegisub/make_unique.h>
#include <libaegisub/io.h>

#include <boost/algorithm/string/trim.hpp>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

namespace {
	using cmd::Command;

	struct validate_audio_open : public Command {
		CMD_TYPE(COMMAND_VALIDATE)
		bool Validate(const agi::Context *c) override {
			return !!c->project->AudioProvider();
		}
	};

struct audio_close final : public validate_audio_open {
	CMD_NAME("audio/close")
	CMD_ICON(close_audio_menu)
	STR_MENU("&Close Audio")
	STR_DISP("Close Audio")
	STR_HELP("Close the currently open audio file")

	void operator()(agi::Context *c) override {
		c->project->CloseAudio();
	}
};

struct audio_open final : public Command {
	CMD_NAME("audio/open")
	CMD_ICON(open_audio_menu)
	STR_MENU("&Open Audio File...")
	STR_DISP("Open Audio File")
	STR_HELP("Open an audio file")

	void operator()(agi::Context *c) override {
		auto str = from_wx(_("Audio Formats") + " (*.aac,*.ac3,*.ape,*.avs,*.dts,*.eac3,*.flac,*.m4a,*.mka,*.mp3,*.mp4,*.ogg,*.opus,*.vpy,*.w64,*.wav,*.wma)|*.aac;*.ac3;*.ape;*.avs;*.dts;*.eac3;*.flac;*.m4a;*.mka;*.mp3;*.mp4;*.ogg;*.opus;*.vpy;*.w64;*.wav;*.wma|"
					+ _("Video Formats") + " (*.asf,*.avi,*.avs,*.d2v,*.m2ts,*.m4v,*.mkv,*.mov,*.mp4,*.mpeg,*.mpg,*.ogm,*.webm,*.wmv,*.ts)|*.asf;*.avi;*.avs;*.d2v;*.m2ts;*.m4v;*.mkv;*.mov;*.mp4;*.mpeg;*.mpg;*.ogm;*.webm;*.wmv;*.ts|"
					+ _("All Files") + " (*.*)|*.*");
		auto filename = OpenFileSelector(_("Open Audio File"), "Path/Last/Audio", "", "", str, c);
		if (!filename.empty())
			c->project->LoadAudio(filename);
	}
};

struct audio_open_blank final : public Command {
	CMD_NAME("audio/open/blank")
	STR_MENU("Open 2h30 Blank Audio")
	STR_DISP("Open 2h30 Blank Audio")
	STR_HELP("Open a 150 minutes blank audio clip, for debugging")

	void operator()(agi::Context *c) override {
		c->project->LoadAudio("dummy-audio:silence?sr=44100&bd=16&ch=1&ln=396900000");
	}
};

struct audio_open_noise final : public Command {
	CMD_NAME("audio/open/noise")
	STR_MENU("Open 2h30 Noise Audio")
	STR_DISP("Open 2h30 Noise Audio")
	STR_HELP("Open a 150 minutes noise-filled audio clip, for debugging")

	void operator()(agi::Context *c) override {
		c->project->LoadAudio("dummy-audio:noise?sr=44100&bd=16&ch=1&ln=396900000");
	}
};

struct audio_open_video final : public Command {
	CMD_NAME("audio/open/video")
	CMD_ICON(open_audio_from_video_menu)
	STR_MENU("Open Audio from &Video")
	STR_DISP("Open Audio from Video")
	STR_HELP("Open the audio from the current video file")
	CMD_TYPE(COMMAND_VALIDATE)

	bool Validate(const agi::Context *c) override {
		return c->project->VideoProvider() && c->project->VideoProvider()->HasAudio();
	}

	void operator()(agi::Context *c) override {
		c->project->LoadAudio(c->project->VideoName());
	}
};

struct audio_reload final : public Command {
	CMD_NAME("audio/reload")
	STR_MENU("Reload Audio")
	STR_DISP("Reload Audio")
	STR_HELP("Reload the current audio file")

	void operator()(agi::Context *c) override {
		c->project->ReloadAudio();
	}
};

struct audio_view_spectrum final : public Command {
	CMD_NAME("audio/view/spectrum")
	STR_MENU("&Spectrum Display")
	STR_DISP("Spectrum Display")
	STR_HELP("Display audio as a frequency-power spectrograph")
	CMD_TYPE(COMMAND_RADIO)

	bool IsActive(const agi::Context *) override {
		return OPT_GET("Audio/Spectrum")->GetBool();
	}

	void operator()(agi::Context *) override {
		OPT_SET("Audio/Spectrum")->SetBool(true);
	}
};

struct audio_view_waveform final : public Command {
	CMD_NAME("audio/view/waveform")
	STR_MENU("&Waveform Display")
	STR_DISP("Waveform Display")
	STR_HELP("Display audio as a linear amplitude graph")
	CMD_TYPE(COMMAND_RADIO)

	bool IsActive(const agi::Context *) override {
		return !OPT_GET("Audio/Spectrum")->GetBool();
	}

	void operator()(agi::Context *) override {
		OPT_SET("Audio/Spectrum")->SetBool(false);
	}
};

struct audio_save_clip final : public Command {
	CMD_NAME("audio/save/clip")
	STR_MENU("Create audio clip")
	STR_DISP("Create audio clip")
	STR_HELP("Save an audio clip of the selected line")
	CMD_TYPE(COMMAND_VALIDATE)

	bool Validate(const agi::Context *c) override {
		return c->project->AudioProvider() && !c->selectionController->GetSelectedSet().empty();
	}

	void operator()(agi::Context *c) override {
		auto const& sel = c->selectionController->GetSelectedSet();
		if (sel.empty()) return;

		auto filename = SaveFileSelector(_("Save audio clip"), "", "", "wav", "", c->parent);
		if (filename.empty()) return;

		agi::Time start = INT_MAX, end = 0;
		for (auto line : sel) {
			start = std::min(start, line->Start);
			end = std::max(end, line->End);
		}

		agi::SaveAudioClip(*c->project->AudioProvider(), filename, start, end);
	}
};

struct audio_extract_vocals final : public validate_audio_open {
	CMD_NAME("audio/extract_vocals")
	STR_MENU("E&xtract Vocals")
	STR_DISP("Extract Vocals")
	STR_HELP("Separate the vocals from the audio with an AI model, save them next to the video and open them")

	void operator()(agi::Context *c) override {
		// Next to the video, else next to the audio; dummy video and audio have no real path
		agi::fs::path source = c->project->VideoName();
		if (!source.is_absolute())
			source = c->project->AudioName();
		if (!source.is_absolute()) {
			wxMessageBox(_("Extracting the vocals needs a video or audio file to save them next to."), _("Extract Vocals"), wxOK | wxICON_ERROR, c->parent);
			return;
		}
		auto output = source.parent_path() / agi::fs::path(source.stem().string() + ".vocals.flac");

		if (agi::fs::FileExists(output)) {
			int answer = wxMessageBox(fmt_tl("%s already exists.\n\nOpen it instead of extracting the vocals again?", to_wx(output.filename().string())),
				_("Extract Vocals"), wxYES_NO | wxCANCEL | wxICON_QUESTION, c->parent);
			if (answer == wxCANCEL) return;
			if (answer == wxYES) {
				c->project->LoadAudio(output);
				return;
			}
		}

		// The vocals from an earlier extraction are open: extract from the
		// video's audio again, which also closes them so that they can be replaced
		if (c->project->AudioName() == output) {
			c->project->LoadAudio(source);
			if (c->project->AudioName() != source)
				return;
		}

		bool done = false;
		DialogProgress progress(c->parent, _("Extract Vocals"));
		progress.Run([&](agi::ProgressSink *ps) {
			done = ai::ExtractVocals(*c->project->AudioProvider(), output, ps);
			// Close by itself on success; errors stay visible in the log
			if (done) ps->SetStayOpen(false);
		});
		if (done)
			c->project->LoadAudio(output);
	}
};

/// Ask for the language of the speech and, for the providers that take them,
/// the key terms, which are kept for the next time
/// @return The language, or empty if cancelled
std::string ChooseSpeechOptions(wxWindow *parent) {
	static const char *const languages[][2] = {
		{"auto", ""},
		{"pt-BR", "Portuguese (Brazil)"},
		{"pt-PT", "Portuguese (Portugal)"},
		{"en-US", "English (United States)"},
		{"en-GB", "English (United Kingdom)"},
		{"es-ES", "Spanish (Spain)"},
		{"es-US", "Spanish (Latin America)"},
		{"fr-FR", "French"},
		{"de-DE", "German"},
		{"it-IT", "Italian"},
		{"ru-RU", "Russian"},
		{"ja-JP", "Japanese"},
		{"ko-KR", "Korean"},
		{"cmn-Hans-CN", "Chinese (Simplified)"},
		{"cmn-Hant-TW", "Chinese (Traditional)"},
	};

	wxArrayString names;
	int selection = 0;
	auto current = OPT_GET("Tool/AI/Speech/Language")->GetString();
	for (auto const& language : languages) {
		if (current == language[0])
			selection = names.size();
		names.push_back(*language[1] ? wxString(language[1]) + " (" + language[0] + ")" : _("Automatic (detect the language)"));
	}

	wxDialog dialog(parent, -1, _("Speech to Text"));
	auto sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(new wxStaticText(&dialog, -1, _("Language spoken in the selected lines:")), wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP));
	auto choice = new wxChoice(&dialog, -1, wxDefaultPosition, wxDefaultSize, names);
	choice->SetSelection(selection);
	sizer->Add(choice, wxSizerFlags().Expand().Border());

	wxTextCtrl *keyterms = nullptr;
	auto provider = OPT_GET("Tool/AI/Speech/Provider")->GetString();
	if (provider == "ElevenLabs" || provider == "Whisper") {
		sizer->Add(new wxStaticText(&dialog, -1, _("Key terms, one per line:")), wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP));
		keyterms = new wxTextCtrl(&dialog, -1, to_wx(OPT_GET("Tool/AI/Speech/Keyterms")->GetString()),
			wxDefaultPosition, dialog.FromDIP(wxSize(400, 150)), wxTE_MULTILINE);
		sizer->Add(keyterms, wxSizerFlags().Expand().Border());
	}
	sizer->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Right().Border());
	dialog.SetSizerAndFit(sizer);
	dialog.CenterOnParent();

	if (dialog.ShowModal() != wxID_OK)
		return std::string();
	std::string language = languages[choice->GetSelection()][0];
	OPT_SET("Tool/AI/Speech/Language")->SetString(language);
	if (keyterms)
		OPT_SET("Tool/AI/Speech/Keyterms")->SetString(from_wx(keyterms->GetValue()));
	return language;
}

struct audio_speech_to_text final : public Command {
	CMD_NAME("audio/speech_to_text")
	STR_MENU("&Speech to Text...")
	STR_DISP("Speech to Text")
	STR_HELP("Replace the text of the selected lines with a transcription of their audio")
	CMD_TYPE(COMMAND_VALIDATE)

	bool Validate(const agi::Context *c) override {
		return c->project->AudioProvider() && !c->selectionController->GetSelectedSet().empty();
	}

	void operator()(agi::Context *c) override {
		// Lines are identified by their number in the grid, which the progress log uses
		std::map<int, std::pair<int, int>> clips;
		std::map<int, AssDialogue *> lines;
		for (auto line : c->selectionController->GetSortedSelection()) {
			if (line->End <= line->Start) continue;
			clips[line->Row + 1] = {line->Start, line->End};
			lines[line->Row + 1] = line;
		}
		if (clips.empty()) return;

		auto language = ChooseSpeechOptions(c->parent);
		if (language.empty()) return;

		std::map<int, std::string> texts;
		DialogProgress progress(c->parent, _("Speech to Text"));
		progress.Run([&](agi::ProgressSink *ps) {
			texts = ai::SpeechToText(*c->project->AudioProvider(), clips, language, ps);
			// An empty result would erase the line; the log lists the lines that
			// failed or had no speech
			for (auto it = texts.begin(); it != texts.end(); )
				it = boost::trim_copy(it->second).empty() ? texts.erase(it) : std::next(it);
			if (texts.size() == clips.size()) ps->SetStayOpen(false);
		});

		for (auto const& text : texts)
			lines[text.first]->Text = text.second;
		if (!texts.empty())
			c->ass->Commit(_("speech to text"), AssFile::COMMIT_DIAG_TEXT);
	}
};

struct audio_auto_timer final : public validate_audio_open {
	CMD_NAME("audio/auto_timer")
	STR_MENU("&Auto Timer...")
	STR_DISP("Auto Timer")
	STR_HELP("Create a line for each stretch of speech in the audio, found from its silences")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		ShowAutoTimerDialog(c);
	}
};

struct audio_play_current_selection final : public validate_audio_open {
	CMD_NAME("audio/play/current")
	STR_MENU("Play current audio selection")
	STR_DISP("Play current audio selection")
	STR_HELP("Play the current audio selection, ignoring changes made while playing")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		c->audioController->PlayRange(c->audioController->GetPrimaryPlaybackRange());
	}
};

struct audio_play_current_line final : public validate_audio_open {
	CMD_NAME("audio/play/line")
	CMD_ICON(button_playline)
	STR_MENU("Play current line")
	STR_DISP("Play current line")
	STR_HELP("Play the audio for the current line")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		AudioTimingController *tc = c->audioController->GetTimingController();
		if (tc)
			c->audioController->PlayRange(tc->GetActiveLineRange());
	}
};

struct audio_play_selection final : public validate_audio_open {
	CMD_NAME("audio/play/selection")
	CMD_ICON(button_playsel)
	STR_MENU("Play audio selection")
	STR_DISP("Play audio selection")
	STR_HELP("Play audio until the end of the selection is reached")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		c->audioController->PlayPrimaryRange();
	}
};

struct audio_play_toggle final : public validate_audio_open {
	CMD_NAME("audio/play/toggle")
	STR_MENU("Play audio selection or stop")
	STR_DISP("Play audio selection or stop")
	STR_HELP("Play selection, or stop playback if it's already playing")

	void operator()(agi::Context *c) override {
		if (c->audioController->IsPlaying())
			c->audioController->Stop();
		else {
			c->videoController->Stop();
			c->audioController->PlayPrimaryRange();
		}
	}
};

struct audio_stop final : public Command {
	CMD_NAME("audio/stop")
	CMD_ICON(button_stop)
	STR_MENU("Stop playing")
	STR_DISP("Stop playing")
	STR_HELP("Stop audio and video playback")
	CMD_TYPE(COMMAND_VALIDATE)

	bool Validate(const agi::Context *c) override {
		return c->audioController->IsPlaying();
	}

	void operator()(agi::Context *c) override {
		c->audioController->Stop();
		c->videoController->Stop();
	}
};

struct audio_play_before final : public validate_audio_open {
	CMD_NAME("audio/play/selection/before")
	CMD_ICON(button_playfivehbefore)
	STR_MENU("Play 500 ms before selection")
	STR_DISP("Play 500 ms before selection")
	STR_HELP("Play 500 ms before selection")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		int begin = c->audioController->GetPrimaryPlaybackRange().begin();
		c->audioController->PlayRange(TimeRange(begin - 500, begin));
	}
};

struct audio_play_after final : public validate_audio_open {
	CMD_NAME("audio/play/selection/after")
	CMD_ICON(button_playfivehafter)
	STR_MENU("Play 500 ms after selection")
	STR_DISP("Play 500 ms after selection")
	STR_HELP("Play 500 ms after selection")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		int end = c->audioController->GetPrimaryPlaybackRange().end();
		c->audioController->PlayRange(TimeRange(end, end + 500));
	}
};

struct audio_play_end final : public validate_audio_open {
	CMD_NAME("audio/play/selection/end")
	CMD_ICON(button_playlastfiveh)
	STR_MENU("Play last 500 ms of selection")
	STR_DISP("Play last 500 ms of selection")
	STR_HELP("Play last 500 ms of selection")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		TimeRange times(c->audioController->GetPrimaryPlaybackRange());
		c->audioController->PlayToEndOfPrimary(times.end() - std::min(500, times.length()));
	}
};

struct audio_play_begin final : public validate_audio_open {
	CMD_NAME("audio/play/selection/begin")
	CMD_ICON(button_playfirstfiveh)
	STR_MENU("Play first 500 ms of selection")
	STR_DISP("Play first 500 ms of selection")
	STR_HELP("Play first 500 ms of selection")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		TimeRange times(c->audioController->GetPrimaryPlaybackRange());
		c->audioController->PlayRange(TimeRange(
			times.begin(),
			times.begin() + std::min(500, times.length())));
	}
};

struct audio_play_to_end final : public validate_audio_open {
	CMD_NAME("audio/play/to_end")
	CMD_ICON(button_playtoend)
	STR_MENU("Play from selection start to end of file")
	STR_DISP("Play from selection start to end of file")
	STR_HELP("Play from selection start to end of file")

	void operator()(agi::Context *c) override {
		c->videoController->Stop();
		c->audioController->PlayToEnd(c->audioController->GetPrimaryPlaybackRange().begin());
	}
};

struct audio_commit final : public validate_audio_open {
	CMD_NAME("audio/commit")
	CMD_ICON(button_audio_commit)
	STR_MENU("Commit")
	STR_DISP("Commit")
	STR_HELP("Commit any pending audio timing changes")

	void operator()(agi::Context *c) override {
		AudioTimingController *tc = c->audioController->GetTimingController();
		if (tc) {
			tc->Commit();
			if(OPT_GET("Audio/Next Line on Commit")->GetBool())
				tc->Next(AudioTimingController::LINE);
		}
	}
};

struct audio_commit_default final : public validate_audio_open {
	CMD_NAME("audio/commit/default")
	STR_MENU("Commit and use default timing for next line")
	STR_DISP("Commit and use default timing for next line")
	STR_HELP("Commit any pending audio timing changes and reset the next line's times to the default")

	void operator()(agi::Context *c) override {
		AudioTimingController *tc = c->audioController->GetTimingController();
		if (tc) {
			tc->Commit();
			tc->Next(AudioTimingController::LINE_RESET_DEFAULT);
		}
	}
};

struct audio_commit_next final : public validate_audio_open {
	CMD_NAME("audio/commit/next")
	STR_MENU("Commit and move to next line")
	STR_DISP("Commit and move to next line")
	STR_HELP("Commit any pending audio timing changes and move to the next line")

	void operator()(agi::Context *c) override {
		AudioTimingController *tc = c->audioController->GetTimingController();
		if (tc) {
			tc->Commit();
			tc->Next(AudioTimingController::LINE);
		}
	}
};

struct audio_commit_stay final : public validate_audio_open {
	CMD_NAME("audio/commit/stay")
	STR_MENU("Commit and stay on current line")
	STR_DISP("Commit and stay on current line")
	STR_HELP("Commit any pending audio timing changes and stay on the current line")

	void operator()(agi::Context *c) override {
		AudioTimingController *tc = c->audioController->GetTimingController();
		if (tc) tc->Commit();
	}
};

struct audio_go_to final : public validate_audio_open {
	CMD_NAME("audio/go_to")
	CMD_ICON(button_audio_goto)
	STR_MENU("Go to selection")
	STR_DISP("Go to selection")
	STR_HELP("Scroll the audio display to center on the current audio selection")

	void operator()(agi::Context *c) override {
		c->audioBox->ScrollToActiveLine();
	}
};

struct audio_scroll_left final : public validate_audio_open {
	CMD_NAME("audio/scroll/left")
		STR_MENU("Scroll left")
		STR_DISP("Scroll left")
		STR_HELP("Scroll the audio display left")

		void operator()(agi::Context *c) override {
			c->audioBox->ScrollAudioBy(-128);
	}
};

struct audio_scroll_right final : public validate_audio_open {
	CMD_NAME("audio/scroll/right")
		STR_MENU("Scroll right")
		STR_DISP("Scroll right")
		STR_HELP("Scroll the audio display right")

		void operator()(agi::Context *c) override {
			c->audioBox->ScrollAudioBy(128);
	}
};

static inline void toggle(const char *opt) {
	OPT_SET(opt)->SetBool(!OPT_GET(opt)->GetBool());
}

struct audio_autoscroll final : public Command {
	CMD_NAME("audio/opt/autoscroll")
	CMD_ICON(toggle_audio_autoscroll)
	STR_MENU("Auto scroll audio display to selected line")
	STR_DISP("Auto scroll audio display to selected line")
	STR_HELP("Auto scroll audio display to selected line")
	CMD_TYPE(COMMAND_TOGGLE)

	bool IsActive(const agi::Context *) override {
		return OPT_GET("Audio/Auto/Scroll")->GetBool();
	}

	void operator()(agi::Context *) override {
		toggle("Audio/Auto/Scroll");
	}
};

struct audio_autocommit final : public Command {
	CMD_NAME("audio/opt/autocommit")
	CMD_ICON(toggle_audio_autocommit)
	STR_MENU("Automatically commit all changes")
	STR_DISP("Automatically commit all changes")
	STR_HELP("Automatically commit all changes")
	CMD_TYPE(COMMAND_TOGGLE)

	bool IsActive(const agi::Context *) override {
		return OPT_GET("Audio/Auto/Commit")->GetBool();
	}

	void operator()(agi::Context *) override {
		toggle("Audio/Auto/Commit");
	}
};

struct audio_autonext final : public Command {
	CMD_NAME("audio/opt/autonext")
	CMD_ICON(toggle_audio_nextcommit)
	STR_MENU("Auto go to next line on commit")
	STR_DISP("Auto go to next line on commit")
	STR_HELP("Automatically go to next line on commit")
	CMD_TYPE(COMMAND_TOGGLE)

	bool IsActive(const agi::Context *) override {
		return OPT_GET("Audio/Next Line on Commit")->GetBool();
	}

	void operator()(agi::Context *) override {
		toggle("Audio/Next Line on Commit");
	}
};

struct audio_toggle_spectrum final : public Command {
	CMD_NAME("audio/opt/spectrum")
	CMD_ICON(toggle_audio_spectrum)
	STR_MENU("Spectrum analyzer mode")
	STR_DISP("Spectrum analyzer mode")
	STR_HELP("Spectrum analyzer mode")
	CMD_TYPE(COMMAND_TOGGLE)

	bool IsActive(const agi::Context *) override {
		return OPT_GET("Audio/Spectrum")->GetBool();
	}

	void operator()(agi::Context *) override {
		toggle("Audio/Spectrum");
	}
};

struct audio_vertical_link final : public Command {
	CMD_NAME("audio/opt/vertical_link")
	CMD_ICON(toggle_audio_link)
	STR_MENU("Link vertical zoom and volume sliders")
	STR_DISP("Link vertical zoom and volume sliders")
	STR_HELP("Link vertical zoom and volume sliders")
	CMD_TYPE(COMMAND_TOGGLE)

	bool IsActive(const agi::Context *) override {
		return OPT_GET("Audio/Link")->GetBool();
	}

	void operator()(agi::Context *) override {
		toggle("Audio/Link");
	}
};

struct audio_split final : public validate_audio_open {
	CMD_NAME("audio/split")
	CMD_ICON(button_audio_split)
	STR_MENU("&Split Line at Audio Position")
	STR_DISP("Split Line at Audio Position")
	STR_HELP("Split the active line in two where the mouse is on the audio, or else at the playback or video position")

	bool Validate(const agi::Context *c) override {
		return validate_audio_open::Validate(c)
			&& c->audioController->GetTimingController()
			&& c->selectionController->GetActiveLine()
			&& !c->karaoke->IsEnabled()
			&& !c->karaoke->IsSplitMode();
	}

	void operator()(agi::Context *c) override {
		int ms = c->audioBox->GetMouseTime();
		if (ms < 0 && c->audioController->IsPlaying())
			ms = c->audioController->GetPlaybackPosition();
		if (ms < 0 && c->project->VideoProvider())
			ms = c->videoController->TimeAtFrame(c->videoController->GetFrameN());
		if (ms < 0) return;

		TimeRange line = c->audioController->GetTimingController()->GetActiveLineRange();
		if (ms - line.begin() < min_split_length || line.end() - ms < min_split_length) return;

		SplitLine(c, c->selectionController->GetActiveLine(), {
			TimeRange(line.begin(), ms),
			TimeRange(ms, line.end())
		});
	}
};

struct audio_split_mode final : public Command {
	CMD_NAME("audio/split_mode")
	CMD_ICON(button_audio_split_mode)
	STR_MENU("Toggle advanced split mode")
	STR_DISP("Toggle advanced split mode")
	STR_HELP("Toggle the advanced split mode, where the parts of a line marked on the audio are dropped and the rest become lines of their own")
	CMD_TYPE(COMMAND_TOGGLE)

	bool IsActive(const agi::Context *c) override {
		return c->karaoke->IsSplitMode();
	}
	void operator()(agi::Context *c) override {
		c->karaoke->SetSplitMode(!c->karaoke->IsSplitMode());
	}
};

struct audio_karaoke final : public Command {
	CMD_NAME("audio/karaoke")
	CMD_ICON(kara_mode)
	STR_MENU("Toggle karaoke mode")
	STR_DISP("Toggle karaoke mode")
	STR_HELP("Toggle karaoke mode")
	CMD_TYPE(COMMAND_TOGGLE)

	bool IsActive(const agi::Context *c) override {
		return c->karaoke->IsEnabled();
	}
	void operator()(agi::Context *c) override {
		c->karaoke->SetEnabled(!c->karaoke->IsEnabled());
	}
};

}

namespace cmd {
	void init_audio() {
		reg(agi::make_unique<audio_autocommit>());
		reg(agi::make_unique<audio_autonext>());
		reg(agi::make_unique<audio_autoscroll>());
		reg(agi::make_unique<audio_close>());
		reg(agi::make_unique<audio_commit>());
		reg(agi::make_unique<audio_commit_default>());
		reg(agi::make_unique<audio_commit_next>());
		reg(agi::make_unique<audio_commit_stay>());
		reg(agi::make_unique<audio_go_to>());
		reg(agi::make_unique<audio_karaoke>());
		reg(agi::make_unique<audio_open>());
		reg(agi::make_unique<audio_open_blank>());
		reg(agi::make_unique<audio_open_noise>());
		reg(agi::make_unique<audio_open_video>());
		reg(agi::make_unique<audio_reload>());
		reg(agi::make_unique<audio_play_after>());
		reg(agi::make_unique<audio_play_before>());
		reg(agi::make_unique<audio_play_begin>());
		reg(agi::make_unique<audio_play_end>());
		reg(agi::make_unique<audio_play_current_selection>());
		reg(agi::make_unique<audio_play_current_line>());
		reg(agi::make_unique<audio_play_selection>());
		reg(agi::make_unique<audio_play_to_end>());
		reg(agi::make_unique<audio_play_toggle>());
		reg(agi::make_unique<audio_save_clip>());
		reg(agi::make_unique<audio_split>());
		reg(agi::make_unique<audio_split_mode>());
		reg(agi::make_unique<audio_extract_vocals>());
		reg(agi::make_unique<audio_speech_to_text>());
		reg(agi::make_unique<audio_auto_timer>());
		reg(agi::make_unique<audio_scroll_left>());
		reg(agi::make_unique<audio_scroll_right>());
		reg(agi::make_unique<audio_stop>());
		reg(agi::make_unique<audio_toggle_spectrum>());
		reg(agi::make_unique<audio_vertical_link>());
		reg(agi::make_unique<audio_view_spectrum>());
		reg(agi::make_unique<audio_view_waveform>());
	}
}
