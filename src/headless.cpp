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

/// @file headless.cpp
/// @brief Running without a GUI (aegisub-cli)

#include "headless.h"

#include <libaegisub/dispatch.h>
#include <libaegisub/exception.h>
#include <libaegisub/format.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <exception>
#include <mutex>
#include <thread>

namespace {
bool enabled = false;
headless::Verbosity verbosity = headless::Verbosity::Normal;
std::atomic<bool> failed{false};
headless::Answers answers;

std::mutex print_mutex;

std::mutex queue_mutex;
std::condition_variable queue_cv;
std::deque<agi::dispatch::Thunk> main_queue;

void Print(std::string const& message) {
	std::lock_guard<std::mutex> lock(print_mutex);
	std::fprintf(stderr, "%s\n", message.c_str());
	std::fflush(stderr);
}

/// Progress of a task, on stderr
class ConsoleProgressSink final : public agi::ProgressSink {
	std::string title;
	std::string message;
	int last_percent = -1;

public:
	ConsoleProgressSink(std::string title) : title(std::move(title)) { }

	void SetIndeterminate() override { }
	void SetTitle(std::string const& t) override { title = t; }
	void SetMessage(std::string const& msg) override {
		if (msg == message) return;
		message = msg;
		headless::Debug(title.empty() ? msg : title + ": " + msg);
	}
	void SetProgress(int64_t cur, int64_t max) override {
		if (max <= 0) return;
		int percent = (int)(cur * 100 / max);
		// Every 10%, to keep the output readable when it goes to a file
		if (percent / 10 == last_percent / 10) return;
		last_percent = percent;
		headless::Debug(agi::format("%s%d%%", title.empty() ? "" : title + ": ", percent));
	}
	void Log(std::string const& str) override {
		auto text = str;
		while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
			text.pop_back();
		size_t start = text.find_first_not_of("\r\n");
		text = start == std::string::npos ? std::string() : text.substr(start);
		if (!text.empty())
			headless::Info(text);
	}
	bool IsCancelled() override { return false; }
	void SetStayOpen(bool) override { }
};
}

namespace headless {
void Enable(Verbosity v) {
	enabled = true;
	verbosity = v;
}

bool Enabled() { return enabled; }

static bool gui = false;
void SetGui(bool g) { gui = g; }
bool HasGui() { return gui; }
Verbosity GetVerbosity() { return verbosity; }
Answers& GetAnswers() { return answers; }

void Info(std::string const& message) {
	if (verbosity != Verbosity::Quiet)
		Print(message);
}

void Debug(std::string const& message) {
	if (verbosity == Verbosity::Verbose)
		Print(message);
}

void Error(std::string const& message) {
	failed = true;
	Print("error: " + message);
}

bool Failed() { return failed; }

static std::atomic<bool> cancelled{false};
void SetCancelled() { cancelled = true; }
bool Cancelled() { return cancelled; }

void InvokeMain(std::function<void()> thunk) {
	{
		std::lock_guard<std::mutex> lock(queue_mutex);
		main_queue.push_back(std::move(thunk));
	}
	queue_cv.notify_all();
}

static void RunThunk(agi::dispatch::Thunk const& thunk) {
	try {
		thunk();
	}
	catch (agi::Exception const& e) {
		Error(e.GetMessage());
	}
	catch (std::exception const& e) {
		Error(e.what());
	}
}

void PumpMain() {
	while (true) {
		agi::dispatch::Thunk thunk;
		{
			std::lock_guard<std::mutex> lock(queue_mutex);
			if (main_queue.empty()) return;
			thunk = std::move(main_queue.front());
			main_queue.pop_front();
		}
		RunThunk(thunk);
	}
}

void Run(std::string const& title, std::function<void(agi::ProgressSink *)> const& task) {
	std::atomic<bool> done{false};
	ConsoleProgressSink sink(title);

	std::thread worker([&] {
		try {
			task(&sink);
		}
		catch (agi::UserCancelException const&) {
			Error("cancelled");
		}
		catch (agi::Exception const& e) {
			Error(e.GetMessage());
		}
		catch (std::exception const& e) {
			Error(e.what());
		}
		{
			std::lock_guard<std::mutex> lock(queue_mutex);
			done = true;
		}
		queue_cv.notify_all();
	});

	// The task may wait for the main thread (agi::dispatch::Main().Sync)
	while (true) {
		agi::dispatch::Thunk thunk;
		{
			std::unique_lock<std::mutex> lock(queue_mutex);
			queue_cv.wait(lock, [&] { return done || !main_queue.empty(); });
			if (main_queue.empty()) break;
			thunk = std::move(main_queue.front());
			main_queue.pop_front();
		}
		RunThunk(thunk);
	}

	worker.join();
	PumpMain();
}
}
