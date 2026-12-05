# End-to-end tests of aegisub-cli:
#   AEGISUB_CLI=build/aegisub-cli python3 -m unittest discover -s tests/cli
# Each test runs with its own empty user folder.
import os
import shutil
import subprocess
import tempfile
import unittest
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
CLI = os.path.abspath(os.environ.get("AEGISUB_CLI", os.path.join(ROOT, "build", "aegisub-cli")))

STYLE = ("Style: Default,DejaVu Sans,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,"
         "0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1")
TEXTS = ["Ação, coração", "Größe, Straße", "Съешь же ещё", "我能吞下玻璃", "{\\pos(320,180)}いろはにほへと 😀"]


def ass(texts=TEXTS, res=(640, 360)):
    events = "\n".join("Dialogue: 0,0:00:0%d.00,0:00:0%d.50,Default,,0,0,0,,%s" % (i, i, t)
                       for i, t in enumerate(texts))
    return ("[Script Info]\nScriptType: v4.00+\nPlayResX: %d\nPlayResY: %d\n\n"
            "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, "
            "BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, "
            "Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n%s\n\n"
            "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n%s\n"
            % (res[0], res[1], STYLE, events))


def texts_of(path):
    with open(path, encoding="utf-8-sig") as f:
        return [line.split(",", 9)[9].rstrip("\n") for line in f if line.startswith("Dialogue:")]


class CliTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="aegisub-cli-test-")
        self.addCleanup(shutil.rmtree, self.dir, True)
        # A user folder with the repository's automation modules and the test macros
        self.home = os.path.join(self.dir, "home")
        auto = os.path.join(self.home, ".aegisub", "automation")
        os.makedirs(os.path.join(auto, "autoload"))
        shutil.copytree(os.path.join(ROOT, "automation", "include"), os.path.join(auto, "include"))
        shutil.copy(os.path.join(HERE, "macros.lua"), os.path.join(auto, "autoload"))
        self.subs = self.path("subtitles ação 日本語.ass")
        with open(self.subs, "w", encoding="utf-8") as f:
            f.write(ass())

    def path(self, name):
        return os.path.join(self.dir, name)

    def cli(self, *args, code=0):
        env = dict(os.environ, HOME=self.home, LANG="C.UTF-8")
        res = subprocess.run([CLI] + list(args), capture_output=True, env=env, cwd=self.dir,
                             text=True, encoding="utf-8", errors="replace", timeout=120)
        self.assertEqual(res.returncode, code, "aegisub-cli %s\n%s%s" % (" ".join(args), res.stdout, res.stderr))
        return res

    def run_macro(self, macro, *args):
        out = self.path("out.ass")
        self.cli("run", self.subs, macro, "-o", out, *args)
        return texts_of(out)


class General(CliTest):
    def test_version_and_help(self):
        self.assertIn("aegisub-cli", self.cli("--version").stdout)
        self.assertIn("Commands:", self.cli("--help").stdout)

    def test_usage_errors(self):
        self.cli(code=2)
        self.cli("no-such-command", code=2)
        self.cli("run", self.subs, code=2)
        self.cli("convert", self.path("missing.ass"), self.path("x.srt"), code=2)


class Convert(CliTest):
    def test_to_srt_and_back(self):
        srt = self.path("output Größe 日本語.srt")
        self.cli("convert", self.subs, srt)
        with open(srt, encoding="utf-8-sig") as f:
            content = f.read()
        for text in TEXTS[:4]:
            self.assertIn(text, content)
        back = self.path("back.ass")
        self.cli("convert", srt, back)
        self.assertEqual(texts_of(back)[:4], TEXTS[:4])

    def test_resample(self):
        out = self.path("resampled.ass")
        self.cli("resample", self.subs, "1280x720", "-o", out)
        with open(out, encoding="utf-8-sig") as f:
            content = f.read()
        self.assertIn("PlayResX: 1280", content)
        self.assertIn("\\pos(640,360)", content)
        self.assertIn("いろはにほへと", content)


class Macros(CliTest):
    def test_list(self):
        out = self.cli("macros", self.subs).stdout
        self.assertIn("Tests/Append", out)
        self.assertIn("Tests/Ação 日本語", out)

    def test_run_on_selected_lines(self):
        texts = self.run_macro("Tests/Append", "--lines", "1,3-4")
        self.assertEqual(texts[0], TEXTS[0] + " ✓ 日本語 😀")
        self.assertEqual(texts[1], TEXTS[1])
        self.assertEqual(texts[2], TEXTS[2] + " ✓ 日本語 😀")
        self.assertEqual(texts[3], TEXTS[3] + " ✓ 日本語 😀")

    def test_run_by_non_ascii_name(self):
        self.assertEqual(self.run_macro("Tests/Ação 日本語", "--lines", "2")[1], "macro with a non-ASCII name")

    def test_run_by_name_in_other_case(self):
        self.assertEqual(self.run_macro("tests/AÇÃO 日本語", "--lines", "2")[1], "macro with a non-ASCII name")

    def test_line_range_past_the_end(self):
        res = self.cli("run", self.subs, "Tests/Append", "-o", self.path("out.ass"), "--lines", "1-2000000000", code=2)
        self.assertIn("the file has", res.stderr)

    def test_in_place(self):
        self.cli("run", self.subs, "Tests/Append", "--in-place", "--lines", "1")
        self.assertEqual(texts_of(self.subs)[0], TEXTS[0] + " ✓ 日本語 😀")

    def test_dialog_answers(self):
        texts = self.run_macro("Tests/Dialog", "--lines", "1", "--set", "text=Hello, 世界", "--set", "choice=Größe",
                               "--set", "flag=true", "--button", "aPPLY")
        self.assertEqual(texts[0], "Apply|Hello, 世界|Größe|true")

    def test_file_answer(self):
        picked = self.path("file Съешь 日本語.txt")
        self.assertEqual(self.run_macro("Tests/File", "--lines", "1", "--file", picked)[0], picked)

    def test_script_error_fails(self):
        res = self.cli("run", self.subs, "Tests/Error", "-o", self.path("out.ass"), code=1)
        self.assertIn("intentional failure: Größe 日本語", res.stdout + res.stderr)
        self.assertFalse(os.path.exists(self.path("out.ass")))


class LuaApis(CliTest):
    def test_process(self):
        self.assertEqual(self.run_macro("Tests/Process", "--lines", "1")[0], "process ok")

    def test_framerate_and_timecodes(self):
        timecodes = self.path("timecodes.txt")
        with open(timecodes, "w") as f:
            f.write("# timecode format v1\nAssume 23.976023976\n")
        texts = self.run_macro("Tests/Framerate", "--lines", "1", "--timecodes", timecodes)
        self.assertEqual(texts[0], "23.976 false # timecode format v2")

    def test_text_extents(self):
        self.assertEqual(self.run_macro("Tests/Text extents", "--lines", "1")[0], "extents ok")

    def test_lfs_directory_iterator(self):
        res = self.cli("run", self.subs, "Tests/lfs", "-o", self.path("out.ass"), "--lines", "1")
        self.assertNotIn("finalizer", res.stdout + res.stderr)
        self.assertEqual(texts_of(self.path("out.ass"))[0], "lfs ok")


class Backup(CliTest):
    def test_backup_and_restore(self):
        self.assertIn("automation", self.cli("backup", "--list").stdout)
        zip_path = self.path("backup Größe 日本語.zip")
        self.cli("backup", "--all", "-o", zip_path)
        with zipfile.ZipFile(zip_path) as z:
            names = z.namelist()
        self.assertIn("manifest.json", names)
        self.assertTrue(any(n.startswith("user/automation/autoload/macros.lua") for n in names), names)
        self.assertIn("automation", self.cli("restore", zip_path, "--list").stdout)

        os.remove(os.path.join(self.home, ".aegisub", "automation", "autoload", "macros.lua"))
        self.cli("restore", zip_path, "--only", "automation,automation")
        self.assertTrue(os.path.exists(os.path.join(self.home, ".aegisub", "automation", "autoload", "macros.lua")))


if __name__ == "__main__":
    unittest.main()
