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

/// @file aegisub_cli.cpp
/// @brief aegisub-cli: run macros and convert subtitles from the command line

#include "ass_dialogue.h"
#include "ass_file.h"
#include "auto4_base.h"
#include "auto4_lua_factory.h"
#include "command/command.h"
#include "compat.h"
#include "headless.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "options.h"
#include "project.h"
#include "selection_controller.h"
#include "subs_controller.h"
#include "subtitles_provider_libass.h"
#include "version.h"

#include <libaegisub/dispatch.h>
#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/io.h>
#include <libaegisub/log.h>
#include <libaegisub/make_unique.h>
#include <libaegisub/path.h>

#include <boost/algorithm/string/case_conv.hpp>
#include <boost/filesystem/operations.hpp>
#include <boost/interprocess/streams/bufferstream.hpp>
#include <boost/locale.hpp>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <locale>
#include <set>
#include <wx/app.h>

namespace {
const char *USAGE = R"(Usage: aegisub-cli <command> [options]

Commands:
  macros  <subtitles>              List the macros that can run on a file
  run     <subtitles> <macro>      Run a macro and save the result
  convert <input> <output>         Convert between subtitle formats
                                   (the format follows the file extension)

Options for run:
  -o, --output FILE     Where to save the result
      --in-place        Save over the input file instead
      --lines LIST      Lines to select, numbered from 1 as in the grid,
                        such as 1-5,10 (default: all)
      --active N        The active line (default: the first selected)
      --set NAME=VALUE  Answer a script dialog control; repeatable
      --button LABEL    Button to press in script dialogs (default: OK)
      --file PATH       Answer a script's request for a file; repeatable,
                        used in order
      --script FILE     Load another automation script; repeatable

Options for run and macros:
      --video FILE      Open a video (frame rate, keyframes and frames for
                        scripts)
      --timecodes FILE  Load timecodes
      --keyframes FILE  Load keyframes

Common options:
      --encoding NAME   Character set of the input (default: detected)
      --fps FPS         Frame rate for formats that need one, such as
                        23.976 or 24000/1001
  -q, --quiet           Print only errors
  -v, --verbose         Print progress, and the controls and buttons of the
                        dialogs scripts show
  -h, --help            Show this help
      --version         Show the version

Settings, scripts and the Python environment are those of Aegisub. Run "aegisub-cli macros <file>" to see macro names.
)";

/// Exit codes
enum {
	EXIT_OK = 0,
	EXIT_FAILED = 1, ///< Something went wrong while doing the work
	EXIT_USAGE = 2   ///< Bad command line
};

struct UsageError {
	std::string message;
};

struct Args {
	std::string command;
	std::vector<std::string> positional;
	std::string output;
	bool in_place = false;
	std::string lines;
	int active = 0;
	std::vector<std::string> scripts;
	std::string video, timecodes, keyframes;
	std::string encoding;
	headless::Verbosity verbosity = headless::Verbosity::Normal;
	bool help = false;
	bool version = false;
};

Args Parse(std::vector<std::string> const& argv) {
	Args args;
	auto& answers = headless::GetAnswers();

	for (size_t i = 0; i < argv.size(); ++i) {
		std::string arg = argv[i];
		std::string value;
		bool has_value = false;

		// --name=value (for --set=NAME=VALUE, the value is NAME=VALUE)
		if (arg.compare(0, 2, "--") == 0) {
			auto eq = arg.find('=');
			if (eq != std::string::npos) {
				value = arg.substr(eq + 1);
				arg = arg.substr(0, eq);
				has_value = true;
			}
		}

		auto next = [&]() -> std::string {
			if (has_value) return value;
			if (i + 1 >= argv.size())
				throw UsageError{arg + " needs a value"};
			return argv[++i];
		};

		if (arg == "-h" || arg == "--help") args.help = true;
		else if (arg == "--version") args.version = true;
		else if (arg == "-q" || arg == "--quiet") args.verbosity = headless::Verbosity::Quiet;
		else if (arg == "-v" || arg == "--verbose") args.verbosity = headless::Verbosity::Verbose;
		else if (arg == "-o" || arg == "--output") args.output = next();
		else if (arg == "--in-place") args.in_place = true;
		else if (arg == "--lines") args.lines = next();
		else if (arg == "--active") {
			auto v = next();
			try { args.active = std::stoi(v); }
			catch (...) { throw UsageError{"--active needs a line number"}; }
		}
		else if (arg == "--set") {
			auto v = next();
			auto eq = v.find('=');
			if (eq == std::string::npos || eq == 0)
				throw UsageError{"--set needs NAME=VALUE"};
			answers.values[v.substr(0, eq)] = v.substr(eq + 1);
		}
		else if (arg == "--button") answers.button = next();
		else if (arg == "--file") answers.files.push_back(next());
		else if (arg == "--script") args.scripts.push_back(next());
		else if (arg == "--video") args.video = next();
		else if (arg == "--timecodes") args.timecodes = next();
		else if (arg == "--keyframes") args.keyframes = next();
		else if (arg == "--encoding") args.encoding = next();
		else if (arg == "--fps") answers.fps = next();
		else if (arg.size() > 1 && arg[0] == '-')
			throw UsageError{"unknown option " + arg};
		else if (args.command.empty())
			args.command = arg;
		else
			args.positional.push_back(arg);
	}
	return args;
}

/// "1-5,10" -> {1, 2, 3, 4, 5, 10}
std::set<int> ParseLines(std::string const& text) {
	std::set<int> lines;
	size_t start = 0;
	while (start <= text.size()) {
		auto end = text.find(',', start);
		if (end == std::string::npos) end = text.size();
		auto part = text.substr(start, end - start);
		start = end + 1;
		if (part.empty()) continue;

		try {
			auto dash = part.find('-');
			int first = std::stoi(part.substr(0, dash));
			int last = dash == std::string::npos ? first : std::stoi(part.substr(dash + 1));
			if (first < 1 || last < first)
				throw UsageError{"invalid line range '" + part + "'"};
			for (int i = first; i <= last; ++i)
				lines.insert(i);
		}
		catch (std::exception const&) {
			throw UsageError{"invalid line range '" + part + "'"};
		}
	}
	return lines;
}

agi::fs::path Absolute(std::string const& path) {
	return boost::filesystem::absolute(agi::fs::path(path));
}

std::string Lower(std::string const& s) {
	return boost::to_lower_copy(s);
}

/// Settings and everything else Aegisub sets up when it starts, without the GUI
void Initialize() {
	{
		// The same UTF-8 locale handling as AegisubApp::OnInit
		auto locale = boost::locale::generator().generate("");
		using codecvt = std::codecvt<wchar_t, char, std::mbstate_t>;
		int result = std::codecvt_base::error;
		if (std::has_facet<codecvt>(locale)) {
			wchar_t test[] = L"\xFFFE";
			char buff[8];
			auto mb = std::mbstate_t();
			const wchar_t* from_next;
			char* to_next;
			result = std::use_facet<codecvt>(locale).out(mb,
				test, std::end(test), from_next,
				buff, std::end(buff), to_next);
		}
		if (result != std::codecvt_base::ok)
			locale = boost::locale::generator().generate("en_US.UTF-8");
		std::locale::global(locale);
	}
	boost::filesystem::path::imbue(std::locale());

	agi::dispatch::Init(headless::InvokeMain);

	config::path = new agi::Path;
	agi::log::log = new agi::log::LogSink;

	// The settings are read but never written: Aegisub itself may be running
#ifdef _WIN32
	// Portable installation: settings in the program folder
	auto conf_local = config::path->Decode("?data/config.json");
	if (agi::fs::FileExists(conf_local)) {
		config::opt = new agi::Options(conf_local, GET_DEFAULT_CONFIG(default_config), agi::Options::FLUSH_SKIP);
		config::path->SetToken("?user", config::path->Decode("?data"));
		config::path->SetToken("?local", config::path->Decode("?data"));
	}
#endif
	if (!config::opt)
		config::opt = new agi::Options(config::path->Decode("?user/config.json"), GET_DEFAULT_CONFIG(default_config), agi::Options::FLUSH_SKIP);
	boost::interprocess::ibufferstream stream((const char *)default_config_platform, sizeof(default_config_platform));
	config::opt->ConfigNext(stream);
	try {
		config::opt->ConfigUser();
	}
	catch (agi::Exception const& e) {
		headless::Info("warning: invalid configuration file: " + e.GetMessage());
	}

	setlocale(LC_NUMERIC, "C");

	// Recent files lists are not touched either
	config::mru = new agi::MRUManager(config::path->Decode("?temp/aegisub-cli-mru.json"), GET_DEFAULT_CONFIG(default_mru), config::opt);

	cmd::init_builtin_commands();
	// Video providers render subtitles with libass
	libass::CacheFonts();
	Automation4::ScriptFactory::Register(agi::make_unique<Automation4::LuaScriptFactory>());

	headless::Debug("Loading automation scripts...");
	config::global_scripts = new Automation4::AutoloadScriptManager(OPT_GET("Path/Automation/Autoload")->GetString());
	headless::PumpMain();
}

void Shutdown() {
	delete config::global_scripts;
	config::global_scripts = nullptr;
	cmd::clear();
	try {
		agi::fs::Remove(config::path->Decode("?temp/aegisub-cli-mru.json"));
	}
	catch (...) { }
}

/// Closes audio and video before the rest, as the main window does: their
/// background work reports to controllers destroyed first
struct ContextDeleter {
	void operator()(agi::Context *c) const {
		c->project->CloseAudio();
		c->project->CloseVideo();
		headless::PumpMain();
		delete c;
	}
};
using ContextPtr = std::unique_ptr<agi::Context, ContextDeleter>;

/// A project with the subtitles and the video and other files given
ContextPtr OpenProject(Args const& args, std::string const& subtitles) {
	ContextPtr c(new agi::Context);

	auto path = Absolute(subtitles);
	if (!agi::fs::FileExists(path))
		throw UsageError{"file not found: " + subtitles};

	headless::Debug("Loading " + path.string() + "...");
	c->project->LoadSubtitles(path, args.encoding, false);
	headless::PumpMain();
	if (c->subsController->Filename() != path)
		return nullptr;

	if (!args.video.empty()) {
		headless::Debug("Loading video " + args.video + "...");
		c->project->LoadVideo(Absolute(args.video));
		headless::PumpMain();
		if (!c->project->VideoProvider())
			return nullptr;
	}
	if (!args.timecodes.empty()) {
		c->project->LoadTimecodes(Absolute(args.timecodes));
		headless::PumpMain();
	}
	if (!args.keyframes.empty()) {
		c->project->LoadKeyframes(Absolute(args.keyframes));
		headless::PumpMain();
	}

	for (auto const& script : args.scripts) {
		auto file = Absolute(script);
		if (!agi::fs::FileExists(file))
			throw UsageError{"script not found: " + script};
		c->local_scripts->Add(Automation4::ScriptFactory::CreateFromFile(file, true));
	}
	headless::PumpMain();

	if (headless::Failed())
		return nullptr;
	return c;
}

/// Select the lines given with --lines and --active (all lines by default)
void SelectLines(agi::Context *c, Args const& args) {
	auto wanted = ParseLines(args.lines);
	Selection selection;
	AssDialogue *active = nullptr;
	int row = 0;
	for (auto& line : c->ass->Events) {
		++row;
		if (wanted.empty() || wanted.count(row)) {
			selection.insert(&line);
			if (!active) active = &line;
		}
		if (row == args.active)
			active = &line;
	}
	if (!wanted.empty() && *wanted.rbegin() > row)
		throw UsageError{agi::format("the file has %d lines, but --lines asks for line %d", row, *wanted.rbegin())};
	if (args.active > row)
		throw UsageError{agi::format("the file has %d lines, but --active is %d", row, args.active)};
	if (active && !selection.count(active))
		selection.insert(active);
	c->selectionController->SetSelectionAndActive(std::move(selection), active);
}

/// Macros: command name -> what the Automation menu shows
std::vector<std::pair<std::string, std::string>> Macros(agi::Context *c) {
	std::vector<std::pair<std::string, std::string>> macros;
	for (auto const& name : cmd::get_registered_commands()) {
		if (name.compare(0, 15, "automation/lua/") != 0) continue;
		macros.emplace_back(name, from_wx(cmd::get(name)->StrDisplay(c)));
	}
	std::sort(macros.begin(), macros.end(), [](auto const& a, auto const& b) { return a.second < b.second; });
	return macros;
}

int ListMacros(Args const& args) {
	if (args.positional.size() != 1)
		throw UsageError{"macros needs a subtitle file"};

	auto c = OpenProject(args, args.positional[0]);
	if (!c) return EXIT_FAILED;
	SelectLines(c.get(), args);

	for (auto const& macro : Macros(c.get())) {
		bool available = cmd::get(macro.first)->Validate(c.get());
		std::cout << macro.second << (available ? "" : "  (not available for this file or selection)") << "\n";
	}
	return EXIT_OK;
}

int RunMacro(Args const& args) {
	if (args.positional.size() != 2)
		throw UsageError{"run needs a subtitle file and a macro name"};
	if (args.output.empty() == !args.in_place)
		throw UsageError{"run needs either -o FILE or --in-place"};

	auto c = OpenProject(args, args.positional[0]);
	if (!c) return EXIT_FAILED;
	SelectLines(c.get(), args);

	// By what the Automation menu shows, case insensitively, or by command name
	auto wanted = Lower(args.positional[1]);
	std::string command;
	std::vector<std::string> similar;
	for (auto const& macro : Macros(c.get())) {
		if (Lower(macro.second) == wanted || macro.first == args.positional[1]) {
			command = macro.first;
			break;
		}
		if (Lower(macro.second).find(wanted) != std::string::npos)
			similar.push_back(macro.second);
	}
	if (command.empty()) {
		std::string message = "no macro named '" + args.positional[1] + "'";
		if (!similar.empty()) {
			message += "; did you mean:";
			for (auto const& name : similar)
				message += "\n  " + name;
		}
		else
			message += " (see aegisub-cli macros " + args.positional[0] + ")";
		headless::Error(message);
		return EXIT_FAILED;
	}

	auto cmd = cmd::get(command);
	if (!cmd->Validate(c.get())) {
		headless::Error("the macro cannot run on this file or selection");
		return EXIT_FAILED;
	}

	auto before = c->subsController->IsModified();
	headless::Debug("Running " + from_wx(cmd->StrDisplay(c.get())) + "...");
	(*cmd)(c.get());
	headless::PumpMain();
	if (headless::Failed())
		return EXIT_FAILED;
	if (headless::Cancelled()) {
		headless::Error("the macro was cancelled; nothing was saved");
		return EXIT_FAILED;
	}

	if (!c->subsController->IsModified() && !before)
		headless::Info("the macro did not change anything");

	auto output = args.in_place ? Absolute(args.positional[0]) : Absolute(args.output);
	c->subsController->Save(output);
	headless::Info("Saved " + output.string());
	return EXIT_OK;
}

int Convert(Args const& args) {
	if (args.positional.size() != 2)
		throw UsageError{"convert needs an input and an output file"};

	auto c = OpenProject(args, args.positional[0]);
	if (!c) return EXIT_FAILED;

	auto output = Absolute(args.positional[1]);
	c->subsController->Save(output);
	headless::Info("Saved " + output.string());
	return EXIT_OK;
}

int Run(Args const& args) {
	if (args.version) {
		std::cout << "aegisub-cli " << GetAegisubLongVersionString() << "\n";
		return EXIT_OK;
	}
	if (args.help || args.command.empty()) {
		std::cout << USAGE;
		return args.help ? EXIT_OK : EXIT_USAGE;
	}
	if (args.command != "macros" && args.command != "run" && args.command != "convert")
		throw UsageError{"unknown command '" + args.command + "'"};

	Initialize();
	int result;
	if (args.command == "macros")
		result = ListMacros(args);
	else if (args.command == "run")
		result = RunMacro(args);
	else
		result = Convert(args);
	Shutdown();
	return headless::Failed() && result == EXIT_OK ? EXIT_FAILED : result;
}

/// The GUI toolkit is started, without showing anything, when it can be: some
/// things such as measuring text need it outside Windows
class CliGuiApp final : public wxApp {
	bool OnInit() override { return true; }
};

class CliConsoleApp final : public wxAppConsole {
	bool OnInit() override { return true; }
};

bool StartWx(int& argc, char **argv) {
#if defined(__WXGTK__)
	bool try_gui = std::getenv("DISPLAY") || std::getenv("WAYLAND_DISPLAY");
#else
	bool try_gui = true;
#endif
	if (try_gui) {
		wxApp::SetInstance(new CliGuiApp);
		if (wxEntryStart(argc, argv)) {
			headless::SetGui(true);
			return true;
		}
		wxEntryCleanup();
	}
	wxApp::SetInstance(new CliConsoleApp);
	return wxEntryStart(argc, argv);
}
}

int main(int argc, char **argv) {
	if (!StartWx(argc, argv)) {
		std::fprintf(stderr, "error: could not initialize wxWidgets\n");
		return EXIT_FAILED;
	}
#if defined(__WXMSW__) || defined(__WXMAC__)
	wxTheApp->SetAppName("Aegisub");
#else
	wxTheApp->SetAppName("aegisub");
#endif

	// The arguments as UTF-8, whatever the system encoding
	std::vector<std::string> argv_utf8;
	for (int i = 1; i < wxTheApp->argc; ++i)
		argv_utf8.push_back(from_wx(wxString(wxTheApp->argv[i])));

	int result;
	try {
		auto args = Parse(argv_utf8);
		headless::Enable(args.verbosity);
		result = Run(args);
	}
	catch (UsageError const& e) {
		std::fprintf(stderr, "error: %s\nRun aegisub-cli --help for usage.\n", e.message.c_str());
		result = EXIT_USAGE;
	}
	catch (agi::Exception const& e) {
		headless::Error(e.GetMessage());
		result = EXIT_FAILED;
	}
	catch (std::exception const& e) {
		headless::Error(e.what());
		result = EXIT_FAILED;
	}

	std::cout.flush();
	wxEntryCleanup();
	return result;
}
