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

#include <libaegisub/process.h>

#include <main.h>

#include <boost/filesystem/fstream.hpp>
#include <boost/filesystem/operations.hpp>
#include <chrono>

namespace ap = agi::process;
using ap::Options;

namespace {
// A shell command line: cmd.exe on Windows, sh elsewhere
Options Shell(std::string const& command) {
	Options o;
#ifdef _WIN32
	o.args = {"cmd", "/d", "/c", command};
#else
	o.args = {"sh", "-c", command};
#endif
	return o;
}
}

TEST(lagi_process, which) {
#ifdef _WIN32
	EXPECT_FALSE(ap::Which("cmd").empty());
#else
	EXPECT_FALSE(ap::Which("sh").empty());
#endif
	EXPECT_TRUE(ap::Which("aegisub-no-such-program").empty());
}

TEST(lagi_process, missing_program_throws) {
	Options o;
	o.args = {"aegisub-no-such-program"};
	EXPECT_THROW(ap::Run(o), ap::ProcessError);
}

TEST(lagi_process, exit_code_and_output) {
	auto res = ap::Run(Shell("echo hello && exit 3"));
	EXPECT_EQ(3, res.exit_code);
	EXPECT_EQ(0u, res.out.find("hello"));
	EXPECT_FALSE(res.cancelled);
}

TEST(lagi_process, stderr_is_separate) {
	auto res = ap::Run(Shell("echo oops 1>&2"));
	EXPECT_EQ(0, res.exit_code);
	EXPECT_TRUE(res.out.empty());
	EXPECT_NE(std::string::npos, res.err.find("oops"));
}

TEST(lagi_process, input_and_lines) {
	Options o;
#ifdef _WIN32
	o.args = {"findstr", "^"};
#else
	o.args = {"cat"};
#endif
	o.input = "first\nsecond\n";
	std::vector<std::string> lines;
	o.on_line = [&](std::string const& line) { lines.push_back(line); };
	auto res = ap::Run(o);
	EXPECT_EQ(0, res.exit_code);
	ASSERT_EQ(2u, lines.size());
	EXPECT_EQ("first", lines[0]);
	EXPECT_EQ("second", lines[1]);
}

TEST(lagi_process, environment) {
#ifdef _WIN32
	auto o = Shell("echo %AEGI_PROCESS_TEST%");
#else
	auto o = Shell("echo $AEGI_PROCESS_TEST");
#endif
	o.env = {{"AEGI_PROCESS_TEST", "value with spaces"}};
	EXPECT_EQ(0u, ap::Run(o).out.find("value with spaces"));
}

TEST(lagi_process, working_directory) {
#ifdef _WIN32
	auto o = Shell("cd");
	o.cwd = "C:\\Windows";
	EXPECT_NE(std::string::npos, ap::Run(o).out.find("C:\\Windows"));
#else
	auto o = Shell("pwd");
	o.cwd = "/";
	EXPECT_EQ("/\n", ap::Run(o).out);
#endif
}

TEST(lagi_process, arguments_round_trip) {
	// Needs a real argv parser on the other side; skipped without Python
	auto python = ap::Which("python");
	if (python.empty()) python = ap::Which("python3");
	if (python.empty()) return;

	Options o;
	o.args = {python.string(), "-c", "import json, sys; print(json.dumps(sys.argv[1:]))",
		"a b", "", "quote\"inside", "trail\\", "back\\\\\"slash", "n\xC3\xA3o"};
	auto res = ap::Run(o);
	ASSERT_EQ(0, res.exit_code) << res.err;
	EXPECT_EQ("[\"a b\", \"\", \"quote\\\"inside\", \"trail\\\\\", \"back\\\\\\\\\\\"slash\", \"n\\u00e3o\"]", res.out.substr(0, res.out.find_last_not_of("\r\n") + 1));
}

TEST(lagi_process, cancel_kills_the_program) {
#ifdef _WIN32
	Options o;
	o.args = {"ping", "-n", "30", "127.0.0.1"};
#else
	auto o = Shell("sleep 30");
#endif
	o.cancelled = [] { return true; };
	auto start = std::chrono::steady_clock::now();
	auto res = ap::Run(o);
	EXPECT_TRUE(res.cancelled);
	EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(10));
}

#ifdef _WIN32
TEST(lagi_process, batch_arguments_are_not_commands) {
	auto dir = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path();
	boost::filesystem::create_directories(dir);
	auto bat = dir / "echo arg.bat";
	{
		boost::filesystem::ofstream f(bat);
		// %1 keeps the quotes: %~1 would expose the & to cmd.exe inside the script itself
		f << "@echo off\r\necho [%1]\r\n";
	}

	Options o;
	o.args = {bat.string(), "a&echo injected"};
	auto res = ap::Run(o);
	EXPECT_EQ(0, res.exit_code);
	EXPECT_NE(std::string::npos, res.out.find("[\"a&echo injected\"]")) << res.out;
	EXPECT_EQ(std::string::npos, res.out.find("\ninjected")) << res.out;

	o.args = {bat.string(), "%PATH%"};
	EXPECT_THROW(ap::Run(o), ap::ProcessError);

	boost::filesystem::remove_all(dir);
}
#else
TEST(lagi_process, relative_program_with_working_directory) {
	auto dir = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path();
	boost::filesystem::create_directories(dir);
	auto script = dir / "tool";
	{
		boost::filesystem::ofstream f(script);
		f << "#!/bin/sh\necho tool ran\n";
	}
	boost::filesystem::permissions(script, boost::filesystem::owner_all);

	Options o;
	o.args = {boost::filesystem::relative(script).string()};
	o.cwd = "/";
	auto res = ap::Run(o);
	EXPECT_EQ(0, res.exit_code) << res.err;
	EXPECT_EQ("tool ran\n", res.out);

	boost::filesystem::remove_all(dir);
}
#endif
