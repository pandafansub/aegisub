# Tests of the AI helper (automation/ai) that need no network, GPU or packages:
#   python3 -m unittest discover -s tests/python
import io
import json
import os
import subprocess
import sys
import tempfile
import types
import unittest
import wave
from unittest import mock

AI_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "automation", "ai")
sys.path.insert(0, AI_DIR)
saved_stdout = sys.stdout
import aegisub_ai  # noqa: E402  (it sends sys.stdout to stderr)
sys.stdout = saved_stdout

# Texts in several scripts, as transcriptions can be in any language
TEXTS = ["Ação, coração", "Größe, Straße", "Съешь же ещё", "我能吞下玻璃", "いろはにほへと",
         "다람쥐", "نص حكيم", "Tiếng Việt", "😀 👨‍👩‍👧‍👦 🇧🇷", "𠀋 𩸽"]


def write_wav(path, frames=1600, rate=16000, value=0):
    with wave.open(path, "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(int(value).to_bytes(2, "little", signed=True) * frames)


def protocol(func, *args):
    """Run func, returning the protocol messages it emitted"""
    out = io.StringIO()
    with mock.patch.object(aegisub_ai, "_protocol", out):
        func(*args)
    return [json.loads(line) for line in out.getvalue().splitlines()]


class Protocol(unittest.TestCase):
    def test_messages_are_json_lines_with_any_text(self):
        for text in TEXTS:
            out = io.StringIO()
            with mock.patch.object(aegisub_ai, "_protocol", out):
                aegisub_ai.emit(log=text)
            line = out.getvalue()
            self.assertTrue(line.endswith("\n"))
            self.assertEqual(line.count("\n"), 1, "one message per line")
            self.assertEqual(json.loads(line), {"log": text})


class Environments(unittest.TestCase):
    def test_env_is_current(self):
        with tempfile.TemporaryDirectory() as env:
            self.assertFalse(aegisub_ai.env_is_current(env), "no pyvenv.cfg")
            base = getattr(sys, "_base_executable", sys.executable)
            version = "%d.%d.%d" % sys.version_info[:3]
            cfg = os.path.join(env, "pyvenv.cfg")
            with open(cfg, "w") as f:
                f.write("home = %s\nversion = %s\n" % (os.path.dirname(base), version))
            self.assertTrue(aegisub_ai.env_is_current(env))
            with open(cfg, "w") as f:
                f.write("home = %s\nversion = 2.7.18\n" % os.path.dirname(base))
            self.assertFalse(aegisub_ai.env_is_current(env), "another Python version")
            with open(cfg, "w") as f:
                f.write("home = /elsewhere\nversion = %s\n" % version)
            self.assertFalse(aegisub_ai.env_is_current(env), "another Python")

    def test_device_key(self):
        with mock.patch("shutil.which", return_value=None):
            self.assertEqual(aegisub_ai.device_key("separation", "cpu"), "cpu")
            self.assertEqual(aegisub_ai.device_key("speech-whisper", "auto"), "cpu")
            self.assertEqual(aegisub_ai.device_key("speech-elevenlabs", "auto"), "any")
        with mock.patch("shutil.which", return_value="/usr/bin/nvidia-smi"):
            self.assertEqual(aegisub_ai.device_key("speech-whisper", "gpu"), "cuda")
            self.assertEqual(aegisub_ai.device_key("speech-whisper", "cpu"), "cpu")

    def test_unknown_feature(self):
        with self.assertRaises(RuntimeError):
            aegisub_ai.feature_spec("nothing")


class Pip(unittest.TestCase):
    def run_pip_with_output(self, lines, code=1):
        proc = mock.MagicMock()
        proc.stdout = iter(line + "\n" for line in lines)
        proc.wait.return_value = code
        with mock.patch("subprocess.Popen", return_value=proc):
            return protocol(aegisub_ai.run_pip, "python", ["pkg"], "Installing...")

    def test_success_reports_download_progress_and_pulses_after_it(self):
        msgs = self.run_pip_with_output(["Collecting pkg", "Progress 50 of 100", "Progress 100 of 100",
                                         "Installing collected packages: pkg"], code=0)
        self.assertIn({"progress": 50, "total": 100}, msgs)
        after = msgs[msgs.index({"progress": 100, "total": 100}) + 1:]
        self.assertIn({"indeterminate": True}, after)

    def test_missing_build(self):
        with self.assertRaises(aegisub_ai.NoBuildError):
            self.run_pip_with_output(["ERROR: No matching distribution found for pkg"])

    def test_offline_is_not_reported_as_missing_build(self):
        with self.assertRaises(RuntimeError) as cm:
            self.run_pip_with_output([
                "WARNING: Retrying after connection broken by 'NewConnectionError(...)': /simple/pkg/",
                "ERROR: No matching distribution found for pkg"])
        self.assertNotIsInstance(cm.exception, aegisub_ai.NoBuildError)
        self.assertIn("internet connection", str(cm.exception))


class Transcribe(unittest.TestCase):
    """The transcribe command with a fake provider"""

    def run_transcribe(self, provider_class, clips):
        module = types.ModuleType("speech.fake")
        module.VERSION = 1
        module.REQUIREMENTS = {"any": []}
        module.Provider = provider_class
        with tempfile.TemporaryDirectory() as root, mock.patch.dict(sys.modules, {"speech.fake": module}), \
                mock.patch.object(aegisub_ai, "lower_priority"), mock.patch("traceback.print_exc"):
            clips_dir = os.path.join(root, "clips")
            os.makedirs(clips_dir)
            for clip in clips:
                write_wav(os.path.join(clips_dir, clip + ".wav"))
            args = types.SimpleNamespace(provider="fake", clips=clips_dir, language="pt-BR", setting=["model=x"],
                                         root=root, device="auto")
            return protocol(aegisub_ai.transcribe, args)

    def test_texts_in_any_script(self):
        class Provider:
            def __init__(self, settings):
                assert settings["model"] == "x"
            def transcribe(self, wav_path, language):
                assert language == "pt-BR"
                return TEXTS[int(os.path.basename(wav_path)[:-4]) - 1]
        clips = [str(i + 1) for i in range(len(TEXTS))]
        msgs = self.run_transcribe(Provider, clips)
        self.assertEqual(msgs[-1], {"result": {"texts": {c: TEXTS[int(c) - 1] for c in clips}}})
        self.assertIn({"message": "Transcribed %d of %d lines" % (len(TEXTS), len(TEXTS))}, msgs)

    def test_empty_and_failed_lines(self):
        class Provider:
            def __init__(self, settings):
                pass
            def transcribe(self, wav_path, language):
                clip = os.path.basename(wav_path)[:-4]
                if clip == "2":
                    raise RuntimeError("Línea 2 falló")
                return "" if clip == "3" else "texto"
        msgs = self.run_transcribe(Provider, ["1", "2", "3"])
        self.assertEqual(msgs[-1], {"result": {"texts": {"1": "texto", "3": ""}}})
        self.assertIn({"log": "Line 2: Línea 2 falló"}, msgs)
        self.assertIn({"log": "Line 3: no speech was recognized"}, msgs)
        self.assertIn({"message": "Transcribed 1 of 3 lines; 1 without recognized speech; 1 failed"}, msgs)

    def test_every_line_failing_is_an_error(self):
        class Provider:
            def __init__(self, settings):
                pass
            def transcribe(self, wav_path, language):
                raise RuntimeError("Ключ API недействителен")
        with self.assertRaises(RuntimeError) as cm:
            self.run_transcribe(Provider, ["1", "2"])
        self.assertEqual(str(cm.exception), "Ключ API недействителен")


class Command(unittest.TestCase):
    def test_errors_reach_aegisub_as_a_protocol_message(self):
        # main() reports errors on the protocol, the traceback on stderr
        res = subprocess.run([sys.executable, os.path.join(AI_DIR, "aegisub_ai.py"), "setup", "nothing",
                              "--root", tempfile.gettempdir()], capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(res.returncode, 1)
        self.assertEqual(json.loads(res.stdout.splitlines()[-1]), {"error": "Unknown feature: nothing"})
        self.assertIn("Traceback", res.stderr)


if __name__ == "__main__":
    unittest.main()
