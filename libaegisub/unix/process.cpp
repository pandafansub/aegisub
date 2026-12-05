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

#include <boost/filesystem/operations.hpp>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

using agi::process::ProcessError;

namespace {
bool IsExecutable(std::string const& path) {
	struct stat st;
	return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(path.c_str(), X_OK) == 0;
}

void MakePipe(int fds[2]) {
	if (pipe(fds) != 0)
		throw ProcessError(std::string("Could not create a pipe: ") + strerror(errno));
	fcntl(fds[0], F_SETFD, FD_CLOEXEC);
	fcntl(fds[1], F_SETFD, FD_CLOEXEC);
}

void CloseFd(int& fd) {
	if (fd >= 0) close(fd);
	fd = -1;
}
}

namespace agi { namespace process {

fs::path Which(std::string const& program) {
	if (program.empty()) return fs::path();
	if (program.find('/') != std::string::npos)
		return IsExecutable(program) ? fs::path(program) : fs::path();

	const char *env_path = getenv("PATH");
	std::string paths = env_path ? env_path : "/usr/local/bin:/usr/bin:/bin";
	size_t start = 0;
	while (start <= paths.size()) {
		size_t end = paths.find(':', start);
		if (end == std::string::npos) end = paths.size();
		std::string dir = paths.substr(start, end - start);
		auto candidate = (dir.empty() ? std::string(".") : dir) + "/" + program;
		if (IsExecutable(candidate))
			return fs::path(candidate);
		start = end + 1;
	}
	return fs::path();
}

Result Run(Options const& opts) {
	if (opts.args.empty())
		throw ProcessError("No program to run");

	auto found = Which(opts.args[0]);
	if (found.empty())
		throw ProcessError("Program not found: " + opts.args[0]);
	// The child changes to cwd before exec, which would change what a relative path means
	auto exe = boost::filesystem::absolute(found).string();

	// Everything the child needs is prepared before forking, as only
	// async-signal-safe calls are allowed between fork and exec
	std::vector<char *> argv;
	for (auto const& arg : opts.args)
		argv.push_back(const_cast<char *>(arg.c_str()));
	argv[0] = const_cast<char *>(exe.c_str());
	argv.push_back(nullptr);

	std::vector<std::string> env_strings;
	std::vector<char *> envp;
	if (!opts.env.empty()) {
		for (char **e = environ; *e; ++e) {
			std::string entry(*e);
			auto name = entry.substr(0, entry.find('='));
			bool overridden = false;
			for (auto const& var : opts.env)
				overridden = overridden || var.first == name;
			if (!overridden)
				env_strings.push_back(std::move(entry));
		}
		for (auto const& var : opts.env)
			env_strings.push_back(var.first + "=" + var.second);
		for (auto& entry : env_strings)
			envp.push_back(&entry[0]);
		envp.push_back(nullptr);
	}
	std::string cwd = opts.cwd.string();

	// Writing to a program that exited must fail with EPIPE instead of killing us
	signal(SIGPIPE, SIG_IGN);

	int in[2], out[2], err[2], exec_err[2];
	MakePipe(in);
	MakePipe(out);
	MakePipe(err);
	MakePipe(exec_err);

	pid_t pid = fork();
	if (pid < 0) {
		for (int *p : {in, out, err, exec_err}) { CloseFd(p[0]); CloseFd(p[1]); }
		throw ProcessError(std::string("Could not start ") + opts.args[0] + ": " + strerror(errno));
	}

	if (pid == 0) {
		// Own process group, so that cancelling also kills whatever the program starts
		setpgid(0, 0);
		dup2(in[0], 0);
		dup2(out[1], 1);
		dup2(err[1], 2);
		if (cwd.empty() || chdir(cwd.c_str()) == 0) {
			if (envp.empty())
				execv(argv[0], argv.data());
			else
				execve(argv[0], argv.data(), envp.data());
		}
		int e = errno;
		(void)!write(exec_err[1], &e, sizeof(e));
		_exit(127);
	}

	setpgid(pid, pid);
	CloseFd(in[0]);
	CloseFd(out[1]);
	CloseFd(err[1]);
	CloseFd(exec_err[1]);

	// The error pipe is closed by a successful exec, or carries its errno
	int exec_errno = 0;
	ssize_t got;
	while ((got = read(exec_err[0], &exec_errno, sizeof(exec_errno))) < 0 && errno == EINTR) ;
	CloseFd(exec_err[0]);
	if (got == sizeof(exec_errno)) {
		CloseFd(in[1]);
		CloseFd(out[0]);
		CloseFd(err[0]);
		waitpid(pid, nullptr, 0);
		throw ProcessError("Could not start " + opts.args[0] + ": " + strerror(exec_errno));
	}

	int in_fd = in[1], out_fd = out[0], err_fd = err[0];
	fcntl(in_fd, F_SETFL, fcntl(in_fd, F_GETFL) | O_NONBLOCK);
	if (opts.input.empty())
		CloseFd(in_fd);

	Result res;
	size_t written = 0;
	bool exited = false;
	int status = 0;
	auto exited_at = std::chrono::steady_clock::time_point::max();

	auto reap = [&] {
		if (!exited && waitpid(pid, &status, WNOHANG) == pid) {
			exited = true;
			exited_at = std::chrono::steady_clock::now();
		}
	};

	auto check_cancelled = [&] {
		if (!res.cancelled && opts.cancelled && opts.cancelled()) {
			res.cancelled = true;
			kill(-pid, SIGKILL);
		}
	};

	try {
		detail::LineSplitter lines(opts.on_line);
		char buf[4096];
		while (out_fd >= 0 || err_fd >= 0) {
			pollfd fds[3];
			int nfds = 0;
			int out_idx = -1, err_idx = -1, in_idx = -1;
			if (out_fd >= 0) { out_idx = nfds; fds[nfds++] = {out_fd, POLLIN, 0}; }
			if (err_fd >= 0) { err_idx = nfds; fds[nfds++] = {err_fd, POLLIN, 0}; }
			if (in_fd >= 0) { in_idx = nfds; fds[nfds++] = {in_fd, POLLOUT, 0}; }

			if (poll(fds, nfds, 50) > 0) {
				if (out_idx >= 0 && fds[out_idx].revents) {
					ssize_t n = read(out_fd, buf, sizeof(buf));
					if (n > 0) {
						res.out.append(buf, n);
						lines.Feed(buf, n);
					}
					else if (n == 0 || errno != EINTR)
						CloseFd(out_fd);
				}
				if (err_idx >= 0 && fds[err_idx].revents) {
					ssize_t n = read(err_fd, buf, sizeof(buf));
					if (n > 0)
						res.err.append(buf, n);
					else if (n == 0 || errno != EINTR)
						CloseFd(err_fd);
				}
				if (in_idx >= 0 && fds[in_idx].revents) {
					ssize_t n = write(in_fd, opts.input.data() + written, opts.input.size() - written);
					if (n > 0)
						written += n;
					if ((n < 0 && errno != EAGAIN && errno != EINTR) || written == opts.input.size())
						CloseFd(in_fd);
				}
			}

			check_cancelled();

			// Something the program started can keep its output open after it exits
			reap();
			if (exited && std::chrono::steady_clock::now() - exited_at > std::chrono::seconds(1))
				break;
		}
		lines.Finish();
	}
	catch (...) {
		kill(-pid, SIGKILL);
		CloseFd(in_fd);
		CloseFd(out_fd);
		CloseFd(err_fd);
		if (!exited) waitpid(pid, nullptr, 0);
		throw;
	}

	CloseFd(in_fd);
	CloseFd(out_fd);
	CloseFd(err_fd);

	// The program may close its output before exiting
	while (!exited) {
		check_cancelled();
		reap();
		if (!exited) usleep(50000);
	}

	if (WIFEXITED(status))
		res.exit_code = WEXITSTATUS(status);
	else if (WIFSIGNALED(status))
		res.exit_code = 128 + WTERMSIG(status);
	return res;
}

} }
