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

/// @file auto4_lua_process.cpp
/// @brief The aegisub.process module: run programs and Python from automation scripts
///
///     local process = require "aegisub.process"
///
///     -- Run a program without a shell or a console window. Returns a table
///     -- {ok, code, stdout, stderr, cancelled}, or nil and a message if the
///     -- program could not be found or started.
///     local res, err = process.run({"pykara", input, output}, {
///         cwd = dir,                  -- working directory
///         env = {NAME = "value"},     -- extra environment variables
///         input = "text",             -- written to standard input
///         on_line = function(line) end, -- each line of standard output, as it arrives
///     })
///
///     -- The same, with Aegisub's Python environment for scripts put in
///     -- front of the arguments
///     local res, err = process.python({"-m", "pykara", input, output})
///
///     process.which("pykara")  -- full path of a program in PATH, or nil
///     process.python_path()    -- the interpreter process.python uses, or nil
///
/// Inside a macro, cancelling the progress dialog kills the program.

#include "auto4_lua.h"

#include "auto4_base.h"
#include "python.h"

#include <libaegisub/lua/utils.h>
#include <libaegisub/process.h>

#include <boost/filesystem/path.hpp>
#include <stdexcept>

namespace {
using namespace agi::lua;

std::vector<std::string> check_args(lua_State *L, int idx) {
	luaL_checktype(L, idx, LUA_TTABLE);
	std::vector<std::string> args;
	size_t n = lua_objlen(L, idx);
	for (size_t i = 1; i <= n; ++i) {
		lua_rawgeti(L, idx, (int)i);
		if (!lua_isstring(L, -1)) {
			lua_pop(L, 1);
			throw std::runtime_error("aegisub.process: argument " + std::to_string(i) + " is not a string");
		}
		args.push_back(get_string(L, -1));
		lua_pop(L, 1);
	}
	if (args.empty())
		throw std::runtime_error("aegisub.process: no program given");
	return args;
}

Automation4::ProgressSink *progress_sink(lua_State *L) {
	lua_getfield(L, LUA_REGISTRYINDEX, "progress_sink");
	Automation4::ProgressSink *ps = nullptr;
	if (lua_type(L, -1) == LUA_TUSERDATA)
		ps = Automation4::LuaProgressSink::GetObjPointer(L, -1);
	lua_pop(L, 1);
	return ps;
}

/// Aegisub's Python environment for scripts; pushes nil and the reason when
/// there is none
agi::fs::path scripts_python(lua_State *L) {
	try {
		auto python = python::ScriptsInterpreter(progress_sink(L));
		if (python.empty()) {
			lua_pushnil(L);
			push_value(L, "Cancelled");
		}
		return python;
	}
	catch (python::Error const& e) {
		lua_pushnil(L);
		push_value(L, e.GetMessage());
		return agi::fs::path();
	}
}

int run(lua_State *L, std::vector<std::string> args, int opts_idx) {
	agi::process::Options opts;
	opts.args = std::move(args);

	int on_line = 0;
	if (!lua_isnoneornil(L, opts_idx)) {
		luaL_checktype(L, opts_idx, LUA_TTABLE);

		lua_getfield(L, opts_idx, "cwd");
		if (lua_isstring(L, -1))
			opts.cwd = agi::fs::path(get_string(L, -1));
		lua_pop(L, 1);

		lua_getfield(L, opts_idx, "input");
		if (lua_isstring(L, -1))
			opts.input = get_string(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, opts_idx, "env");
		if (lua_istable(L, -1)) {
			lua_pushnil(L);
			while (lua_next(L, -2)) {
				if (lua_type(L, -2) == LUA_TSTRING && lua_isstring(L, -1))
					opts.env.emplace_back(get_string(L, -2), get_string(L, -1));
				lua_pop(L, 1);
			}
		}
		lua_pop(L, 1);

		lua_getfield(L, opts_idx, "on_line");
		if (lua_isfunction(L, -1))
			on_line = lua_gettop(L);
		else
			lua_pop(L, 1);
	}

	if (on_line) {
		opts.on_line = [=](std::string const& line) {
			lua_pushvalue(L, on_line);
			push_value(L, line);
			if (lua_pcall(L, 1, 0, 0)) {
				auto err = get_string_or_default(L, -1);
				lua_pop(L, 1);
				throw std::runtime_error(err);
			}
		};
	}

	// Follow the macro's progress dialog, if there is one
	auto ps = progress_sink(L);
	if (ps)
		opts.cancelled = [=] { return ps->IsCancelled(); };

	agi::process::Result res;
	try {
		res = agi::process::Run(opts);
	}
	catch (agi::process::ProcessError const& e) {
		lua_pushnil(L);
		push_value(L, e.GetMessage());
		return 2;
	}

	lua_createtable(L, 0, 5);
	set_field(L, "ok", res.exit_code == 0 && !res.cancelled);
	set_field(L, "code", res.exit_code);
	set_field(L, "stdout", res.out);
	set_field(L, "stderr", res.err);
	set_field(L, "cancelled", res.cancelled);
	return 1;
}

int process_run(lua_State *L) {
	return run(L, check_args(L, 1), 2);
}

int process_python(lua_State *L) {
	auto args = check_args(L, 1);
	auto interpreter = scripts_python(L);
	if (interpreter.empty())
		return 2;
	args.insert(args.begin(), interpreter.string());
	return run(L, std::move(args), 2);
}

int push_path_or_nil(lua_State *L, agi::fs::path const& path) {
	if (path.empty())
		lua_pushnil(L);
	else
		push_value(L, path);
	return 1;
}

int process_which(lua_State *L) {
	return push_path_or_nil(L, agi::process::Which(check_string(L, 1)));
}

int process_python_path(lua_State *L) {
	auto interpreter = scripts_python(L);
	if (interpreter.empty())
		return 2;
	push_value(L, interpreter);
	return 1;
}
}

namespace Automation4 {
int luaopen_process(lua_State *L) {
	lua_createtable(L, 0, 4);
	set_field<process_run>(L, "run");
	set_field<process_python>(L, "python");
	set_field<process_which>(L, "which");
	set_field<process_python_path>(L, "python_path");
	return 1;
}
}
