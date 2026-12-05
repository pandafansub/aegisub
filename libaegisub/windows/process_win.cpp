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

#include "libaegisub/process.h"

#include "../common/process_lines.h"
#include "libaegisub/charset_conv_win.h"


#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cwctype>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using agi::charset::ConvertW;
using agi::process::ProcessError;

namespace {
struct Handle {
	HANDLE h = nullptr;
	Handle() = default;
	explicit Handle(HANDLE h) : h(h) { }
	Handle(Handle const&) = delete;
	Handle& operator=(Handle const&) = delete;
	~Handle() { reset(); }
	void reset(HANDLE n = nullptr) {
		if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
		h = n;
	}
	HANDLE release() { HANDLE r = h; h = nullptr; return r; }
	operator HANDLE() const { return h; }
};

std::string LastError() {
	wchar_t *msg = nullptr;
	FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
		nullptr, GetLastError(), 0, reinterpret_cast<wchar_t *>(&msg), 0, nullptr);
	if (!msg) return "unknown error";
	std::wstring str(msg);
	LocalFree(msg);
	while (!str.empty() && std::iswspace(str.back())) str.pop_back();
	return ConvertW(str);
}

std::wstring GetEnv(const wchar_t *name) {
	DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
	if (!size) return std::wstring();
	std::wstring value(size, L'\0');
	value.resize(GetEnvironmentVariableW(name, &value[0], size));
	return value;
}

std::wstring Upper(std::wstring str) {
	std::transform(str.begin(), str.end(), str.begin(), [](wchar_t c) { return (wchar_t)std::towupper(c); });
	return str;
}

std::vector<std::wstring> SplitList(std::wstring const& list) {
	std::vector<std::wstring> items;
	size_t start = 0;
	while (start <= list.size()) {
		size_t end = list.find(L';', start);
		if (end == std::wstring::npos) end = list.size();
		auto item = list.substr(start, end - start);
		item.erase(std::remove(item.begin(), item.end(), L'"'), item.end());
		if (!item.empty()) items.push_back(std::move(item));
		start = end + 1;
	}
	return items;
}

bool IsFile(std::wstring const& path) {
	DWORD attr = GetFileAttributesW(path.c_str());
	return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

/// Try the path as given if it has an extension, then with each of PATHEXT
std::wstring FindExecutable(std::wstring const& base) {
	size_t name_start = base.find_last_of(L"\\/:");
	name_start = name_start == std::wstring::npos ? 0 : name_start + 1;
	if (base.find(L'.', name_start) != std::wstring::npos && IsFile(base))
		return base;

	auto exts = GetEnv(L"PATHEXT");
	for (auto const& ext : SplitList(exts.empty() ? L".COM;.EXE;.BAT;.CMD" : exts)) {
		if (IsFile(base + ext))
			return base + ext;
	}
	return std::wstring();
}

/// Quote an argument so that CommandLineToArgvW and the MSVC runtime parse it back unchanged
/// @param special Characters that make the argument need quotes
void AppendQuoted(std::wstring& cmd, std::wstring const& arg, const wchar_t *special = L" \t\n\v\"") {
	if (!arg.empty() && arg.find_first_of(special) == std::wstring::npos) {
		cmd += arg;
		return;
	}

	cmd += L'"';
	for (auto it = arg.begin(); ; ++it) {
		size_t backslashes = 0;
		while (it != arg.end() && *it == L'\\') {
			++it;
			++backslashes;
		}

		if (it == arg.end()) {
			cmd.append(backslashes * 2, L'\\');
			break;
		}
		cmd.append(*it == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
		cmd += *it;
	}
	cmd += L'"';
}

/// The inherited environment with the given variables replaced, as a
/// sorted environment block for CreateProcessW
std::wstring BuildEnvironment(std::vector<std::pair<std::string, std::string>> const& overrides) {
	std::map<std::wstring, std::pair<std::wstring, std::wstring>> vars; // upper-case name -> (name, value)

	if (wchar_t *env = GetEnvironmentStringsW()) {
		for (wchar_t *p = env; *p; p += wcslen(p) + 1) {
			std::wstring entry(p);
			// Entries such as "=C:=C:\dir" start with '='
			size_t eq = entry.find(L'=', 1);
			if (eq == std::wstring::npos) continue;
			auto name = entry.substr(0, eq);
			vars[Upper(name)] = {name, entry.substr(eq + 1)};
		}
		FreeEnvironmentStringsW(env);
	}

	for (auto const& var : overrides) {
		auto name = ConvertW(var.first);
		vars[Upper(name)] = {name, ConvertW(var.second)};
	}

	std::wstring block;
	for (auto const& var : vars) {
		block += var.second.first;
		block += L'=';
		block += var.second.second;
		block += L'\0';
	}
	block += L'\0';
	return block;
}

/// Wait for a thread blocked in synchronous pipe I/O, interrupting the I/O if needed
void StopThread(std::thread& thread, std::atomic<bool> const& done) {
	if (!thread.joinable()) return;
	while (!done) {
		CancelSynchronousIo(thread.native_handle());
		Sleep(10);
	}
	thread.join();
}
}

namespace agi { namespace process {

fs::path Which(std::string const& program) {
	auto name = ConvertW(program);
	if (name.empty()) return fs::path();

	if (name.find_first_of(L"\\/:") != std::wstring::npos)
		return fs::path(FindExecutable(name));

	for (auto dir : SplitList(GetEnv(L"PATH"))) {
		if (dir.back() != L'\\' && dir.back() != L'/')
			dir += L'\\';
		auto found = FindExecutable(dir + name);
		if (!found.empty())
			return fs::path(found);
	}
	return fs::path();
}

Result Run(Options const& opts) {
	if (opts.args.empty())
		throw ProcessError("No program to run");

	auto exe = Which(opts.args[0]).wstring();
	if (exe.empty())
		throw ProcessError("Program not found: " + opts.args[0]);

	// Batch files can only be run through cmd.exe, which would run what
	// follows & or | in an argument as a command and expand %VAR%: arguments
	// with its special characters are quoted, and those quotes cannot protect
	// are refused
	const wchar_t *cmd_special = L" \t\n\v\"&|<>^()";
	std::wstring application = exe, cmdline;
	auto ext = Upper(fs::path(exe).extension().wstring());
	bool batch = ext == L".BAT" || ext == L".CMD";
	if (batch) {
		application = GetEnv(L"ComSpec");
		if (application.empty())
			application = L"cmd.exe";
		cmdline = L"cmd.exe /d /s /c \"";
	}
	AppendQuoted(cmdline, exe, batch ? cmd_special : L" \t\n\v\"");
	for (size_t i = 1; i < opts.args.size(); ++i) {
		auto arg = ConvertW(opts.args[i]);
		if (batch && arg.find_first_of(L"%\"\r\n") != std::wstring::npos)
			throw ProcessError("Arguments of batch files cannot contain %, \" or line breaks: " + opts.args[i]);
		cmdline += L' ';
		AppendQuoted(cmdline, arg, batch ? cmd_special : L" \t\n\v\"");
	}
	if (batch)
		cmdline += L'"';

	// Pipes for the standard streams; only the child's ends are inheritable
	SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
	Handle in_r, in_w, out_r, out_w, err_r, err_w;
	auto make_pipe = [&](Handle& r, Handle& w, bool child_reads) {
		HANDLE hr, hw;
		if (!CreatePipe(&hr, &hw, &sa, 0))
			throw ProcessError("Could not create a pipe: " + LastError());
		r.reset(hr);
		w.reset(hw);
		SetHandleInformation(child_reads ? hw : hr, HANDLE_FLAG_INHERIT, 0);
	};
	make_pipe(in_r, in_w, true);
	make_pipe(out_r, out_w, false);
	make_pipe(err_r, err_w, false);

	// Restrict inheritance to these three handles, so that programs started
	// concurrently from other threads don't keep each other's pipes open
	HANDLE inherit[] = { in_r, out_w, err_w };
	SIZE_T attr_size = 0;
	InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
	std::vector<char> attr_buf(attr_size);
	auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
	if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size))
		throw ProcessError("Could not start " + opts.args[0] + ": " + LastError());
	struct AttrGuard {
		LPPROC_THREAD_ATTRIBUTE_LIST attrs;
		~AttrGuard() { DeleteProcThreadAttributeList(attrs); }
	} attr_guard{attrs};
	UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit), nullptr, nullptr);

	STARTUPINFOEXW si{};
	si.StartupInfo.cb = sizeof(si);
	si.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
	si.StartupInfo.wShowWindow = SW_HIDE;
	si.StartupInfo.hStdInput = in_r;
	si.StartupInfo.hStdOutput = out_w;
	si.StartupInfo.hStdError = err_w;
	si.lpAttributeList = attrs;

	std::wstring env;
	if (!opts.env.empty())
		env = BuildEnvironment(opts.env);
	std::wstring cwd = opts.cwd.wstring();

	// The job lets cancelling also kill whatever the program started
	Handle job(CreateJobObjectW(nullptr, nullptr));

	std::vector<wchar_t> cmd_buf(cmdline.begin(), cmdline.end());
	cmd_buf.push_back(L'\0');
	PROCESS_INFORMATION pi{};
	DWORD flags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED;
	if (!CreateProcessW(application.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE, flags,
			env.empty() ? nullptr : &env[0], cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi))
		throw ProcessError("Could not start " + opts.args[0] + ": " + LastError());

	Handle process(pi.hProcess), thread(pi.hThread);
	if (job && !AssignProcessToJobObject(job, process))
		job.reset();
	ResumeThread(thread);

	// Close the child's ends so that reads see EOF once it exits
	in_r.reset();
	out_w.reset();
	err_w.reset();

	auto kill = [&] {
		if (job) TerminateJobObject(job, 1);
		else TerminateProcess(process, 1);
	};

	Result res;
	auto check_cancelled = [&] {
		if (!res.cancelled && opts.cancelled && opts.cancelled()) {
			res.cancelled = true;
			kill();
		}
	};

	std::mutex m;
	std::condition_variable cv;
	std::deque<std::string> chunks;
	std::atomic<bool> out_done{false}, err_done{false}, in_done{false};

	std::thread out_reader([&] {
		char buf[4096];
		DWORD n;
		while (ReadFile(out_r, buf, sizeof(buf), &n, nullptr) && n) {
			std::lock_guard<std::mutex> lock(m);
			chunks.emplace_back(buf, n);
			cv.notify_one();
		}
		std::lock_guard<std::mutex> lock(m);
		out_done = true;
		cv.notify_one();
	});
	std::thread err_reader([&] {
		char buf[4096];
		DWORD n;
		while (ReadFile(err_r, buf, sizeof(buf), &n, nullptr) && n)
			res.err.append(buf, n);
		err_done = true;
	});
	HANDLE input = in_w.release();
	std::thread writer([&] {
		const char *data = opts.input.data();
		size_t left = opts.input.size();
		DWORD n;
		while (left && WriteFile(input, data, (DWORD)std::min<size_t>(left, 65536), &n, nullptr)) {
			data += n;
			left -= n;
		}
		CloseHandle(input);
		in_done = true;
	});

	auto stop_threads = [&] {
		StopThread(out_reader, out_done);
		StopThread(err_reader, err_done);
		StopThread(writer, in_done);
	};

	try {
		detail::LineSplitter lines(opts.on_line);
		auto exited_at = std::chrono::steady_clock::time_point::max();
		for (;;) {
			std::deque<std::string> ready;
			bool eof;
			{
				std::unique_lock<std::mutex> lock(m);
				cv.wait_for(lock, std::chrono::milliseconds(50), [&] { return !chunks.empty() || out_done; });
				ready.swap(chunks);
				eof = out_done;
			}
			for (auto const& chunk : ready) {
				res.out += chunk;
				lines.Feed(chunk.data(), chunk.size());
			}
			if (eof) break;

			check_cancelled();

			// Something the program started can keep its output open after it exits
			auto now = std::chrono::steady_clock::now();
			if (exited_at == std::chrono::steady_clock::time_point::max()) {
				if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0)
					exited_at = now;
			}
			else if (now - exited_at > std::chrono::seconds(1))
				break;
		}
		lines.Finish();
	}
	catch (...) {
		kill();
		stop_threads();
		throw;
	}

	// The program may close its output before exiting
	while (WaitForSingleObject(process, 50) == WAIT_TIMEOUT)
		check_cancelled();

	// Let the other streams drain, then interrupt them in case something the
	// program started still holds them open
	for (int i = 0; i < 100 && !(err_done && in_done); ++i)
		Sleep(10);
	stop_threads();

	DWORD code = (DWORD)-1;
	GetExitCodeProcess(process, &code);
	res.exit_code = (int)code;
	return res;
}

} }
