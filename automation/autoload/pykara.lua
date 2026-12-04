-- Pykara bridge: runs the Pykara CLI (https://github.com/pandafansub/pykara) on
-- the saved subtitle file and replaces the generated "fx" lines with its output.
--
-- Pykara is run with the Python interpreter set in Preferences > Automation
-- (python from PATH if none is set) or, failing that, as the `pykara` command in PATH.

local process = require "aegisub.process"

script_name = "Pykara Templater"
script_description = "Apply Pykara templates with the installed Python CLI"
script_author = "Pykara"
script_version = "0.5"

local DIALOG_WIDTH = 60
local TEXTBOX_HEIGHT = 10
local FX_EFFECT = "fx"
local SOURCE_EFFECTS = {
    karaoke = true,
}
-- Runs the CLI's main function. "python -m pykara.interfaces.cli.main" works
-- too, but makes Python warn (RuntimeWarning) as the package imports main.
local PYKARA_RUN = "import sys; sys.argv[0] = 'pykara'; from pykara.interfaces.cli import main; sys.exit(main())"

local function is_absolute_path(path)
    return path:match("^/") or path:match("^%a:[/\\]") or path:match("^\\\\")
end

local function join_path(dir, name)
    local separator = package.config:sub(1, 1)
    if dir:sub(-1) == "/" or dir:sub(-1) == "\\" then
        return dir .. name
    end
    return dir .. separator .. name
end

local function current_subtitle_path()
    local dir = aegisub.decode_path("?script")
    local name = aegisub.file_name()
    if not name or name == "" or not dir or dir == "" or dir == "?script" then
        return nil
    end
    if is_absolute_path(name) then
        return name
    end
    return join_path(dir, name)
end

local function new_temp_path(suffix)
    math.randomseed(os.time())
    local name = ("pykara-%d-%06d-%s"):format(os.time(), math.random(0, 999999), suffix)
    return join_path(aegisub.decode_path("?temp"), name)
end

local function read_file(path)
    local file = io.open(path, "rb")
    if not file then
        return nil
    end
    local content = file:read("*a")
    file:close()
    return content
end

local function show_text(text)
    aegisub.dialog.display({
        {
            class = "textbox",
            x = 0,
            y = 0,
            width = DIALOG_WIDTH,
            height = TEXTBOX_HEIGHT,
            text = text,
        },
    }, {"OK"})
end

local function strip_ansi(text)
    return ((text or ""):gsub("\27%[[%d;]*m", ""))
end

local function trim_output(text)
    local lines = {}
    for line in strip_ansi(text):gmatch("[^\r\n]+") do
        line = line:gsub("%s+$", "")
        if line ~= "" then
            table.insert(lines, line)
        end
    end
    return table.concat(lines, "\n")
end

local function missing_module(stderr)
    return stderr:match("No module named ['\"]?pykara") ~= nil
end

-- Runs Pykara and returns the process result, or nil and an error message.
-- The Python interpreter set in Preferences > Automation (e.g. a virtual
-- environment's python) comes first; the pykara command in PATH is the fallback.
local function run_pykara(input_path, output_path, extra_args)
    local function command(...)
        local args = {...}
        for _, arg in ipairs(extra_args) do
            table.insert(args, arg)
        end
        return args
    end

    local python = process.python_path()
    if python then
        local res, err = process.python(command("-c", PYKARA_RUN, input_path, output_path))
        if not res or res.cancelled or not missing_module(res.stderr) then
            return res, err
        end
    end

    local program = process.which("pykara")
    if program then
        return process.run(command(program, input_path, output_path))
    end

    if python then
        return nil, ("Pykara is not installed in the Python interpreter used by Aegisub:\n%s\n\n"
            .. "Install it with:\n\"%s\" -m pip install pykara\n\n"
            .. "or choose the interpreter (or virtual environment) that has it in "
            .. "Preferences > Automation."):format(python, python)
    end
    return nil, "Python was not found and the pykara command is not in PATH.\n\n"
        .. "Install Pykara (pip install pykara), or set the Python interpreter that has it in "
        .. "Preferences > Automation."
end

local function parse_ass_time(value)
    local hours, minutes, seconds, centiseconds = value:match("^(%d+):(%d%d):(%d%d)%.(%d%d)$")
    if not hours then
        error("Invalid ASS time: " .. tostring(value))
    end
    return ((tonumber(hours) * 60 + tonumber(minutes)) * 60 + tonumber(seconds)) * 1000
        + tonumber(centiseconds) * 10
end

local function split_event_fields(value)
    local fields = {}
    local rest = value
    for _ = 1, 9 do
        local current, next_rest = rest:match("^([^,]*),(.*)$")
        if not current then
            break
        end
        table.insert(fields, current)
        rest = next_rest
    end
    table.insert(fields, rest)
    return fields
end

local function parse_event_line(raw_line)
    local kind, body = raw_line:match("^(%a+):%s*(.*)$")
    local fields = split_event_fields(body)
    return {
        class = "dialogue",
        section = "[Events]",
        comment = kind == "Comment",
        layer = tonumber(fields[1]) or 0,
        start_time = parse_ass_time(fields[2] or "0:00:00.00"),
        end_time = parse_ass_time(fields[3] or "0:00:00.00"),
        style = fields[4] or "",
        actor = fields[5] or "",
        margin_l = tonumber(fields[6]) or 0,
        margin_r = tonumber(fields[7]) or 0,
        margin_t = tonumber(fields[8]) or 0,
        margin_b = tonumber(fields[8]) or 0,
        effect = fields[9] or "",
        text = fields[10] or "",
        extra = {},
    }
end

-- Returns the fx lines of a Pykara output file, or nil and an error message
local function parse_generated_lines(content)
    local lines = {}
    local in_events = false

    for raw_line in content:gmatch("[^\r\n]+") do
        local section = raw_line:match("^%s*(%[[^%]]+%])%s*$")
        if section then
            in_events = section == "[Events]"
        elseif in_events and (raw_line:match("^Dialogue: ") or raw_line:match("^Comment: ")) then
            local ok, line = pcall(parse_event_line, raw_line)
            if not ok then
                return nil, tostring(line)
            end
            if line.effect:lower() == FX_EFFECT then
                table.insert(lines, line)
            end
        end
    end

    return lines
end

local function remove_fx_lines(subs)
    for i = #subs, 1, -1 do
        local line = subs[i]
        if line.class == "dialogue" and line.effect == FX_EFFECT then
            subs.delete(i)
        end
    end
end

local function comment_source_lines(subs)
    for i = 1, #subs do
        local line = subs[i]
        if line.class == "dialogue" and not line.comment and SOURCE_EFFECTS[line.effect:lower()] then
            line.comment = true
            subs[i] = line
        end
    end
end

local function has_playback_fps(subs)
    for i = 1, #subs do
        local line = subs[i]
        if line.class == "info" and line.key == "PlaybackFPS" and line.value:match("%S") then
            return true
        end
        if line.class == "dialogue" then
            return false
        end
    end
    return false
end

local function last_end_time(subs)
    local last = 0
    for i = 1, #subs do
        local line = subs[i]
        if line.class == "dialogue" and line.end_time > last then
            last = line.end_time
        end
    end
    return last
end

-- Frame rate arguments for Pykara's frame-by-frame templates, from the open
-- video or loaded timecodes. PlaybackFPS in the file takes precedence, and
-- without a frame rate Pykara falls back to the file's dummy video, if any.
-- Returns the arguments and a file to delete afterwards, or nil and an error.
local function framerate_args(subs)
    if not aegisub.framerate or has_playback_fps(subs) then
        return {}
    end
    local framerate = aegisub.framerate()
    if not framerate then
        return {}
    end

    if not framerate.vfr then
        return {"--fps", ("%d/%d"):format(framerate.numerator, framerate.denominator)}
    end

    -- Pykara requires the timecodes to cover every line
    local min_frames = (aegisub.frame_from_ms(last_end_time(subs)) or 0) + 2
    local path = new_temp_path("timecodes.txt")
    local ok, err = aegisub.save_timecodes(path, min_frames)
    if not ok then
        return nil, "Could not write the video's timecodes: " .. tostring(err)
    end
    return {"--timecodes", path}, path
end

local function apply_template(subs)
    local input_path = current_subtitle_path()
    if not input_path then
        show_text("Save the subtitle file first: Pykara reads it from disk.")
        return
    end

    aegisub.progress.title("Pykara")
    aegisub.progress.task("Running Pykara...")

    local extra_args, temp_file = framerate_args(subs)
    if not extra_args then
        show_text(temp_file)
        return
    end

    local output_path = new_temp_path("output.ass")
    local res, err = run_pykara(input_path, output_path, extra_args)
    local content = read_file(output_path)
    os.remove(output_path)
    if temp_file then
        os.remove(temp_file)
    end

    if not res then
        show_text(err)
        return
    end
    if res.cancelled then
        return
    end

    local messages = trim_output(res.stderr)
    if not res.ok then
        if messages == "" then
            messages = trim_output(res.stdout)
        end
        if messages == "" then
            messages = ("Pykara failed (exit code %d) without any output."):format(res.code)
        end
        show_text(messages)
        return
    end

    if not content or content == "" then
        show_text("Pykara did not write an output file.\n\n" .. messages)
        return
    end

    local generated, parse_err = parse_generated_lines(content)
    if not generated then
        show_text("Could not read Pykara's output: " .. parse_err)
        return
    end

    remove_fx_lines(subs)
    for _, line in ipairs(generated) do
        subs.append(line)
    end
    comment_source_lines(subs)
    aegisub.set_undo_point("Pykara: apply template")

    -- Warnings
    if messages ~= "" then
        show_text(messages)
    end
end

local function remove_fx(subs)
    remove_fx_lines(subs)
    aegisub.set_undo_point("Pykara: remove FX")
end

aegisub.register_macro(script_name .. "/Apply template", script_description, apply_template)
aegisub.register_macro(script_name .. "/Remove FX",
    "Remove dialogue lines whose Effect field is exactly `fx`.", remove_fx)
