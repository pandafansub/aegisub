-- Macros for tests/cli/test_cli.py. A failed check raises an error, which
-- makes aegisub-cli fail; results the test reads are written into line texts.
local process = require "aegisub.process"
local lfs = require "lfs"

script_name = "aegisub-cli tests"

local function check(condition, message)
    if not condition then error(message, 2) end
end

local function each_selected(subs, sel, f)
    for _, i in ipairs(sel) do
        local line = subs[i]
        f(line)
        subs[i] = line
    end
end

aegisub.register_macro("Tests/Append", "", function(subs, sel)
    each_selected(subs, sel, function(line) line.text = line.text .. " ✓ 日本語 😀" end)
end)

aegisub.register_macro("Tests/Ação 日本語", "", function(subs, sel)
    each_selected(subs, sel, function(line) line.text = "macro with a non-ASCII name" end)
end)

aegisub.register_macro("Tests/Dialog", "", function(subs, sel)
    local button, result = aegisub.dialog.display({
        {class = "edit", name = "text", x = 0, y = 0, width = 10, height = 1, value = "default"},
        {class = "dropdown", name = "choice", x = 0, y = 1, width = 10, height = 1,
         items = {"one", "two", "Größe"}, value = "one"},
        {class = "checkbox", name = "flag", x = 0, y = 2, width = 10, height = 1, value = false},
    }, {"Apply", "Cancel"})
    each_selected(subs, sel, function(line)
        line.text = string.format("%s|%s|%s|%s", tostring(button), result.text, result.choice,
            tostring(result.flag))
    end)
end)

aegisub.register_macro("Tests/File", "", function(subs, sel)
    local path = aegisub.dialog.open("Pick a file", "", "", "All files|*.*", false, true)
    each_selected(subs, sel, function(line) line.text = tostring(path) end)
end)

aegisub.register_macro("Tests/Process", "", function(subs, sel)
    local text = "Ação Größe Съешь 日本語 😀"
    local res, err = process.run({"printf", "%s", text})
    check(res, err)
    check(res.ok and res.code == 0, "printf failed")
    check(res.stdout == text, "stdout changed: " .. res.stdout)
    local lines = {}
    res = process.run({"printf", "um\\ndois\\n"}, {on_line = function(l) table.insert(lines, l) end})
    check(res.ok and #lines == 2 and lines[2] == "dois", "on_line")
    res = process.run({"sh", "-c", "exit 3"})
    check(not res.ok and res.code == 3, "exit code")
    res, err = process.run({"a-program-that-does-not-exist"})
    check(res == nil and err, "a missing program is an error")
    check(process.which("sh"), "which")
    each_selected(subs, sel, function(line) line.text = "process ok" end)
end)

aegisub.register_macro("Tests/Framerate", "", function(subs, sel)
    local fps = aegisub.framerate()
    check(fps, "no frame rate")
    local path = aegisub.decode_path("?temp") .. "/aegisub-cli-test-timecodes.txt"
    local ok, err = aegisub.save_timecodes(path, 10)
    check(ok, err)
    local f = io.open(path)
    local header = f:read("*l")
    f:close()
    os.remove(path)
    each_selected(subs, sel, function(line)
        line.text = string.format("%.3f %s %s", fps.fps, tostring(fps.vfr), header)
    end)
end)

aegisub.register_macro("Tests/Text extents", "", function(subs, sel)
    local style
    for i = 1, #subs do
        if subs[i].class == "style" then style = subs[i] break end
    end
    local w1, h1 = aegisub.text_extents(style, "Ação")
    local w2, h2 = aegisub.text_extents(style, "Ação 日本語")
    check(w1 > 0 and h1 > 0, "no extents")
    check(w2 > w1, "longer text is not wider")
    each_selected(subs, sel, function(line) line.text = "extents ok" end)
end)

aegisub.register_macro("Tests/lfs", "", function(subs, sel)
    local dir = aegisub.decode_path("?user")
    for _ = 1, 10 do
        local it, obj = lfs.dir(dir)
        it(obj)
    end
    collectgarbage()
    collectgarbage()
    local it, obj = lfs.dir(dir)
    it(obj)
    obj:close()
    obj:close()
    check(it(obj) == nil, "next after close")
    each_selected(subs, sel, function(line) line.text = "lfs ok" end)
end)

aegisub.register_macro("Tests/Error", "", function()
    error("intentional failure: Größe 日本語")
end)
