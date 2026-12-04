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

/// @file headless.h
/// @brief Running without a GUI (aegisub-cli)
///
/// Code that would show a window (progress dialogs, script dialogs, file
/// pickers, message boxes) checks Enabled() and uses what is here instead.

#pragma once

#include <libaegisub/background_runner.h>

#include <deque>
#include <functional>
#include <map>
#include <string>

namespace agi { class ProgressSink; }

namespace headless {
enum class Verbosity { Quiet, Normal, Verbose };

/// Answers to the questions scripts and file formats ask
struct Answers {
	/// Script dialog control name -> value
	std::map<std::string, std::string> values;
	/// Label of the script dialog button to press; empty for the default one
	std::string button;
	/// Files given to file open/save prompts, in order
	std::deque<std::string> files;
	/// Frame rate for formats that need one, such as "23.976" or "24000/1001"
	std::string fps;
};

void Enable(Verbosity verbosity);
bool Enabled();

/// The GUI toolkit was started (macOS, where text_extents needs it)
void SetGui(bool gui);
bool HasGui();
Verbosity GetVerbosity();

Answers& GetAnswers();

void Info(std::string const& message);
void Debug(std::string const& message);
/// Also makes Failed() true
void Error(std::string const& message);
bool Failed();

/// A script cancelled itself
void SetCancelled();
bool Cancelled();

/// What agi::dispatch uses to run something on the main thread
void InvokeMain(std::function<void()> thunk);
void PumpMain();

/// Run a task on a background thread, printing its progress and running what
/// it queues for the main thread meanwhile. Errors are printed (see Failed).
void Run(std::string const& title, std::function<void(agi::ProgressSink *)> const& task);

/// What runs tasks instead of a progress dialog (DialogProgress)
class Runner final : public agi::BackgroundRunner {
	std::string title;
public:
	explicit Runner(std::string title = "") : title(std::move(title)) { }
	void Run(std::function<void(agi::ProgressSink *)> task) override { headless::Run(title, task); }
};
}
