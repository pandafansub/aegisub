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

#include "ai.h"

#include "compat.h"
#include "options.h"
#include "python.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/background_runner.h>
#include <libaegisub/fs.h>
#include <libaegisub/io.h>
#include <libaegisub/json.h>
#include <libaegisub/log.h>
#include <libaegisub/path.h>
#include <libaegisub/process.h>

#include <boost/algorithm/string/case_conv.hpp>
#include <boost/algorithm/string/trim.hpp>
#include <boost/filesystem/operations.hpp>
#include <boost/scope_exit.hpp>
#include <sstream>
#include <wx/intl.h>

namespace {
agi::fs::path DataDir() {
	return config::path->Decode("?user/ai");
}

/// The last lines of a program's error output
std::string Tail(std::string text, size_t lines) {
	boost::trim_right(text);
	size_t pos = text.size();
	while (lines-- && pos > 0 && pos != std::string::npos)
		pos = text.rfind('\n', pos - 1);
	return pos == std::string::npos || pos >= text.size() ? text : text.substr(pos + 1);
}

/// Run a command of the helper, showing its progress on ps
/// @return The command's result, or an empty object if it was cancelled
json::Object RunHelper(agi::fs::path const& python, std::vector<std::string> const& args, agi::ProgressSink *ps) {
	auto script = config::path->Decode("?data/automation/ai/aegisub_ai.py");
	if (!agi::fs::FileExists(script))
		throw ai::Error("The AI helper script is missing: " + script.string());

	agi::process::Options opts;
	opts.args = {python.string(), "-X", "utf8", script.string()};
	opts.args.insert(opts.args.end(), args.begin(), args.end());
	opts.env = {{"PYTHONUNBUFFERED", "1"}, {"PYTHONIOENCODING", "utf-8"}};
	opts.cancelled = [=] { return ps->IsCancelled(); };

	json::Object result;
	std::string error;
	opts.on_line = [&](std::string const& line) {
		if (line.empty() || line[0] != '{') return;
		try {
			std::istringstream stream(line);
			json::UnknownElement parsed = agi::json_util::parse(stream);
			json::Object& msg = parsed;
			auto field = [&](const char *name) -> json::UnknownElement * {
				auto it = msg.find(name);
				return it == msg.end() ? nullptr : &it->second;
			};

			if (auto value = field("message"))
				ps->SetMessage(static_cast<json::String const&>(*value));
			if (auto value = field("progress")) {
				auto total = field("total");
				ps->SetProgress(static_cast<json::Integer const&>(*value),
					total ? std::max<json::Integer>(1, static_cast<json::Integer const&>(*total)) : 100);
			}
			if (field("indeterminate"))
				ps->SetIndeterminate();
			if (auto value = field("log"))
				ps->Log(static_cast<json::String const&>(*value) + "\n");
			if (auto value = field("result"))
				result = std::move(static_cast<json::Object&>(*value));
			if (auto value = field("error"))
				error = static_cast<json::String const&>(*value);
		}
		catch (...) {
			LOG_W("ai/helper") << "Unexpected output: " << line;
		}
	};

	auto res = agi::process::Run(opts);
	if (res.cancelled)
		return json::Object();

	if (res.exit_code != 0 || !error.empty()) {
		// Keep the whole traceback for bug reports
		auto log_path = DataDir() / "last_error.log";
		try {
			agi::fs::CreateDirectory(DataDir());
			agi::io::Save(log_path).Get() << res.err;
		}
		catch (...) { }

		if (error.empty())
			error = Tail(res.err, 15);
		throw ai::Error(error + "\n\n(Details: " + log_path.string() + ")");
	}
	return result;
}

/// Install what a feature of the helper needs, if it isn't yet
/// @return The interpreter to run the feature with, or an empty path if cancelled
agi::fs::path Setup(std::string const& feature, agi::ProgressSink *ps) {
	std::vector<std::string> args{"setup", feature, "--root", DataDir().string(),
		"--device", OPT_GET("Tool/AI/Device")->GetString()};

	// The user's own installation, or a virtual environment managed by Aegisub
	// based on the bundled interpreter (the packages need a Python version
	// they have wheels for)
	agi::fs::path python;
	auto configured = OPT_GET("Tool/AI/Python")->GetString();
	if (!configured.empty()) {
		python = config::path->Decode(configured);
		args.push_back("--external");
	}
	else {
		python = python::BundledInterpreter();
		if (python.empty())
			python = python::ScriptInterpreter();
	}
	if (python.empty())
		throw ai::Error("Python was not found. Reinstall Aegisub with the AI tools, or choose a Python installation in Preferences > AI.");

	auto result = RunHelper(python, args, ps);
	if (ps->IsCancelled())
		return agi::fs::path();
	return agi::fs::path(static_cast<json::String const&>(result["python"]));
}
}

namespace ai {
bool ExtractVocals(agi::AudioProvider const& audio, agi::fs::path const& output, agi::ProgressSink *ps) {
	// MDX-Net models run with ONNX Runtime; the others need PyTorch
	auto model = OPT_GET("Tool/AI/Separation Model")->GetString();
	auto python = Setup(agi::fs::HasExtension(model, "onnx") ? "separation" : "roformer", ps);
	if (python.empty())
		return false;

	ps->SetMessage(from_wx(_("Preparing the audio...")));
	ps->SetIndeterminate();
	auto wav = config::path->Decode("?temp") / agi::fs::path(output.stem().string() + ".aegisub-vocals-input.wav");
	BOOST_SCOPE_EXIT_ALL(&) {
		try { agi::fs::Remove(wav); } catch (...) { }
		// Written by the helper while it works, left behind if it is cancelled
		try { agi::fs::Remove(output.string() + ".part"); } catch (...) { }
	};
	const double duration = (double)audio.GetNumSamples() / audio.GetSampleRate();
	agi::SaveAudioClip(audio, wav, 0, (int)(duration * 1000) + 1);
	if (ps->IsCancelled())
		return false;

	RunHelper(python, {"separate",
		"--input", wav.string(),
		"--output", output.string(),
		"--duration", std::to_string(duration),
		"--model", model,
		"--root", DataDir().string(),
		"--device", OPT_GET("Tool/AI/Device")->GetString()}, ps);
	return !ps->IsCancelled();
}

std::map<int, std::string> SpeechToText(agi::AudioProvider const& audio, std::map<int, std::pair<int, int>> const& clips,
	std::string const& language, agi::ProgressSink *ps)
{
	auto provider = boost::to_lower_copy(OPT_GET("Tool/AI/Speech/Provider")->GetString());
	auto python = Setup("speech-" + provider, ps);
	if (python.empty())
		return {};

	std::vector<std::string> args{"transcribe", "--provider", provider, "--language", language,
		"--root", DataDir().string(), "--device", OPT_GET("Tool/AI/Device")->GetString()};
	auto setting = [&](std::string const& key, std::string const& value) {
		args.push_back("--setting");
		args.push_back(key + "=" + value);
	};
	if (provider == "google") {
		auto key = OPT_GET("Tool/AI/Speech/Google/Credentials")->GetString();
		setting("credentials", key.empty() ? key : config::path->Decode(key).string());
		setting("location", OPT_GET("Tool/AI/Speech/Google/Location")->GetString());
		setting("model", OPT_GET("Tool/AI/Speech/Google/Model")->GetString());
	}
	else if (provider == "whisper")
		setting("model", OPT_GET("Tool/AI/Speech/Whisper/Model")->GetString());

	ps->SetMessage(from_wx(_("Preparing the audio...")));
	ps->SetIndeterminate();
	auto dir = config::path->Decode("?temp") / boost::filesystem::unique_path("aegisub-speech-%%%%%%%%");
	agi::fs::CreateDirectory(dir);
	BOOST_SCOPE_EXIT_ALL(&) {
		boost::system::error_code ec;
		boost::filesystem::remove_all(dir, ec);
	};
	for (auto const& clip : clips)
		agi::SaveAudioClip(audio, dir / (std::to_string(clip.first) + ".wav"), clip.second.first, clip.second.second, true);
	args.push_back("--clips");
	args.push_back(dir.string());

	auto result = RunHelper(python, args, ps);
	std::map<int, std::string> texts;
	if (ps->IsCancelled())
		return texts;
	for (auto const& text : static_cast<json::Object const&>(result["texts"]))
		texts[std::stoi(text.first)] = static_cast<json::String const&>(text.second);
	return texts;
}
}
