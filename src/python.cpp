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

#include "python.h"

#include <libaegisub/background_runner.h>
#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>
#include <libaegisub/process.h>

#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/algorithm/string/trim.hpp>
#include <boost/filesystem/operations.hpp>
#include <mutex>

#include "options.h"

namespace {
// The same build as the Windows installer's (tools/win-installer-setup.ps1).
// 3.14 is the version both Pykara (3.14 or newer) and onnxruntime-directml
// (up to 3.14) support.
const char *const VERSION = "3.14";
#ifndef _WIN32
const char *const URL = "https://github.com/astral-sh/python-build-standalone/releases/download/"
	"20261201/cpython-3.14.10%2B20261201-";
#if defined(__APPLE__) && (defined(__aarch64__) || defined(__arm64__))
const char *const TARGET = "aarch64-apple-darwin";
const char *const SHA256 = "ade4bddbbe48904b26c1ac6fd2f54e68e6a33c90ff8dc3f2d45e441a8a950937";
#elif defined(__APPLE__)
const char *const TARGET = "x86_64-apple-darwin";
const char *const SHA256 = "a64526ad7a225fc47b48b299f537f9abccbc615709c6fa4eb0c4d97d4543af03";
#elif defined(__aarch64__)
const char *const TARGET = "aarch64-unknown-linux-gnu";
const char *const SHA256 = "f413a2ffa1d4eedac2e2a8bff20a9940fc1a7f8e7710a9519fee6268180de8ec";
#else
const char *const TARGET = "x86_64-unknown-linux-gnu";
const char *const SHA256 = "aba74de36483922c75f15c424def465a0024885e5b01bf53cb56e465329af83c";
#endif
#endif

std::mutex mutex;

agi::process::Result Run(std::vector<std::string> args, agi::ProgressSink *ps) {
	agi::process::Options opts;
	opts.args = std::move(args);
	if (ps)
		opts.cancelled = [=] { return ps->IsCancelled(); };
	try {
		return agi::process::Run(opts);
	}
	catch (agi::process::ProcessError const& e) {
		throw python::Error(e.GetMessage());
	}
}

void Status(agi::ProgressSink *ps, std::string const& message) {
	if (!ps) return;
	ps->SetMessage(message);
	ps->SetIndeterminate();
}

#ifndef _WIN32
/// curl, wget, sha256sum or shasum and tar, which these systems have
bool Download(agi::fs::path const& dir, agi::ProgressSink *ps) {
	auto archive = (dir.parent_path() / "python.tar.gz").string();
	std::string url = std::string(URL) + TARGET + "-install_only.tar.gz";

	Status(ps, agi::format("Downloading Python %s for Aegisub (about 30 MB, only once)...", VERSION));
	agi::fs::CreateDirectory(dir.parent_path());
	auto res = !agi::process::Which("curl").empty()
		? Run({"curl", "-fsSL", "--retry", "3", "-o", archive, url}, ps)
		: Run({"wget", "-q", "-O", archive, url}, ps);
	if (res.cancelled) return false;
	if (res.exit_code != 0)
		throw python::Error("Could not download Python from " + url + ":\n" + res.err);

	res = !agi::process::Which("sha256sum").empty()
		? Run({"sha256sum", archive}, ps)
		: Run({"shasum", "-a", "256", archive}, ps);
	if (res.cancelled) return false;
	// sha256sum starts the line with \ when the file name has a backslash
	if (!boost::starts_with(boost::trim_left_copy_if(res.out, boost::is_any_of("\\")), SHA256)) {
		agi::fs::Remove(archive);
		throw python::Error("The downloaded Python is not the expected file: " + res.out + res.err);
	}

	Status(ps, "Installing Python...");
	agi::fs::path part = dir.string() + ".part";
	boost::system::error_code ec;
	boost::filesystem::remove_all(part, ec);
	agi::fs::CreateDirectory(part);
	res = Run({"tar", "-xzf", archive, "-C", part.string()}, ps);
	agi::fs::Remove(archive);
	if (res.cancelled || res.exit_code != 0) {
		boost::filesystem::remove_all(part, ec);
		if (res.cancelled) return false;
		throw python::Error("Could not extract Python:\n" + res.err);
	}
	agi::fs::Rename(part, dir);
	return true;
}
#endif
}

namespace python {
agi::fs::path Interpreter(agi::ProgressSink *ps) {
#ifdef _WIN32
	auto path = config::path->Decode("?data/python/python.exe");
	if (!agi::fs::FileExists(path))
		throw Error("Aegisub's Python is missing (" + path.string() + "). Install Aegisub again.");
	return path;
#else
	std::lock_guard<std::mutex> lock(mutex);
	auto dir = config::path->Decode("?user/python") / (std::string("cpython-") + VERSION);
	auto path = dir / "python/bin/python3";
	if (!agi::fs::FileExists(path) && !Download(dir, ps))
		return agi::fs::path();
	return path;
#endif
}

agi::fs::path ScriptsInterpreter(agi::ProgressSink *ps) {
	auto base = Interpreter(ps);
	if (base.empty())
		return base;

	std::lock_guard<std::mutex> lock(mutex);
	auto env = config::path->Decode("?user/python") / (std::string("scripts-") + VERSION);
#ifdef _WIN32
	auto path = env / "Scripts/python.exe";
#else
	auto path = env / "bin/python";
#endif
	if (agi::fs::FileExists(path))
		return path;

	Status(ps, "Preparing Python for scripts...");
	auto res = Run({base.string(), "-m", "venv", env.string()}, ps);
	if (res.cancelled)
		return agi::fs::path();
	if (res.exit_code != 0 || !agi::fs::FileExists(path))
		throw Error("Could not make the Python environment for scripts:\n" + res.err);
	return path;
}
}
