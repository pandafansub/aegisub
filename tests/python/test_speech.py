# Tests of the speech-to-text providers (automation/ai/speech), with their
# libraries replaced by stand-ins: no network, keys or packages needed.
import os
import sys
import tempfile
import types
import unittest
import wave
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "automation", "ai"))
import speech  # noqa: E402

try:
    import numpy
except ImportError:
    numpy = None


def write_wav(path, samples, rate):
    with wave.open(path, "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(b"".join(int(s).to_bytes(2, "little", signed=True) for s in samples))


def stub_modules(**modules):
    """sys.modules entries for dotted names, creating the parent packages"""
    entries = {}
    for name, attrs in modules.items():
        parts = name.split(".")
        for i in range(1, len(parts) + 1):
            entries.setdefault(".".join(parts[:i]), types.ModuleType(".".join(parts[:i])))
        for key, value in attrs.items():
            setattr(entries[name], key, value)
    return mock.patch.dict(sys.modules, entries)


class Loading(unittest.TestCase):
    def test_providers(self):
        for name in ("whisper", "google", "elevenlabs"):
            provider = speech.load(name)
            self.assertIsInstance(provider.VERSION, int)
            self.assertTrue(provider.REQUIREMENTS)

    def test_unknown_and_invalid_names(self):
        for name in ("nothing", "../aegisub_ai", "a b"):
            with self.assertRaises(RuntimeError):
                speech.load(name)


class ApiError(Exception):
    def __init__(self, status_code=None, body=None):
        super().__init__(body)
        self.status_code = status_code
        self.body = body


class ElevenLabs(unittest.TestCase):
    def provider(self, convert, key="  sk_test \r\n", settings=None):
        client = types.SimpleNamespace(speech_to_text=types.SimpleNamespace(convert=convert))
        self.keys = []

        def make_client(api_key):
            self.keys.append(api_key)
            return client

        with stub_modules(**{"elevenlabs.client": {"ElevenLabs": make_client},
                             "elevenlabs.core.api_error": {"ApiError": ApiError}}), \
                mock.patch.dict(os.environ, {"ELEVENLABS_API_KEY": key} if key is not None else {}, clear=False):
            if key is None:
                os.environ.pop("ELEVENLABS_API_KEY", None)
            return speech.load("elevenlabs").Provider(settings or {})

    def test_request_and_text(self):
        calls = []

        def convert(file, **options):
            calls.append(options)
            return types.SimpleNamespace(text="  こんにちは、ação 😀  ")

        provider = self.provider(convert)
        self.assertEqual(self.keys, ["sk_test"], "the key is trimmed")
        with tempfile.TemporaryDirectory() as d:
            wav = os.path.join(d, "1.wav")
            write_wav(wav, [0] * 160, 16000)
            self.assertEqual(provider.transcribe(wav, "pt-BR"), "こんにちは、ação 😀")
            provider.transcribe(wav, "auto")
            provider.transcribe(wav, "cmn-Hans-CN")
        self.assertEqual(calls[0], {"model_id": "scribe_v2", "tag_audio_events": False,
                                    "timestamps_granularity": "none", "language_code": "pt"})
        self.assertNotIn("language_code", calls[1], "auto lets ElevenLabs detect the language")
        self.assertEqual(calls[2]["language_code"], "cmn")

    def test_keyterms(self):
        calls = []

        def convert(file, **options):
            calls.append(options)
            return types.SimpleNamespace(text="x")

        with tempfile.TemporaryDirectory() as d:
            wav = os.path.join(d, "1.wav")
            write_wav(wav, [0] * 160, 16000)
            self.provider(convert, settings={"keyterms": " Konoha \r\n  Uzumaki   Naruto\n\nKonoha\n木ノ葉\u3000隠れ\n"}).transcribe(wav, "auto")
            self.provider(convert, settings={"keyterms": " \n "}).transcribe(wav, "auto")
        self.assertEqual(calls[0]["keyterms"], ["Konoha", "Uzumaki Naruto", "木ノ葉 隠れ"])
        self.assertNotIn("keyterms", calls[1], "no key terms, no surcharge")

        with self.assertRaises(RuntimeError) as cm:
            self.provider(convert, settings={"keyterms": "\n".join("t%d" % i for i in range(1001))})
        self.assertIn("there are 1001", str(cm.exception))

    def test_missing_key(self):
        with self.assertRaises(RuntimeError) as cm:
            self.provider(lambda **_: None, key=None)
        self.assertIn("API key", str(cm.exception))

    def test_errors(self):
        cases = [
            (401, {"detail": {"status": "invalid_api_key", "message": "Invalid API key"}}, "did not accept the API key"),
            (400, {"detail": {"message": "API key ID used as API key"}}, "did not accept the API key"),
            (401, {"detail": {"status": "missing_permissions", "message": "missing speech_to_text"}},
             "does not allow Speech to Text"),
            (422, {"detail": "model_id inválido"}, "answered 422: model_id inválido"),
        ]
        with tempfile.TemporaryDirectory() as d:
            wav = os.path.join(d, "1.wav")
            write_wav(wav, [0] * 160, 16000)
            for status, body, expected in cases:
                def convert(file, **options):
                    raise ApiError(status, body)
                with self.assertRaises(RuntimeError) as cm:
                    self.provider(convert).transcribe(wav, "auto")
                self.assertIn(expected, str(cm.exception))


class Google(unittest.TestCase):
    def test_missing_credentials(self):
        stubs = {"google.api_core.client_options": {"ClientOptions": object},
                 "google.cloud.speech_v2": {"SpeechClient": object},
                 "google.cloud.speech_v2.types": {"cloud_speech": object},
                 "google.oauth2": {"service_account": object}}
        with stub_modules(**stubs):
            with self.assertRaises(RuntimeError) as cm:
                speech.load("google").Provider({"credentials": ""})
        self.assertIn("service account key", str(cm.exception))


class Whisper(unittest.TestCase):
    def test_language(self):
        whisper = speech.load("whisper")
        self.assertIsNone(whisper._whisper_language("auto"))
        self.assertEqual(whisper._whisper_language("pt-BR"), "pt")
        self.assertEqual(whisper._whisper_language("ja-JP"), "ja")
        self.assertEqual(whisper._whisper_language("cmn-Hant-TW"), "zh")

    @unittest.skipIf(numpy is None, "numpy is not installed")
    def test_load_wav_resamples_to_16khz(self):
        whisper = speech.load("whisper")
        with tempfile.TemporaryDirectory() as d:
            wav = os.path.join(d, "1.wav")
            write_wav(wav, [16384] * 48000, 48000)  # 1 s at 48 kHz, half scale
            samples = whisper._load_wav(wav)
        self.assertEqual(len(samples), 16000)
        self.assertAlmostEqual(float(numpy.median(samples)), 0.5, places=2)

    @unittest.skipIf(numpy is None, "numpy is not installed")
    def test_transcribe_joins_segments(self):
        seen = {}

        class WhisperModel:
            def __init__(self, model, **kwargs):
                seen["model"] = model

            def transcribe(self, audio, language, hotwords, **kwargs):
                seen["language"] = language
                seen.setdefault("hotwords", []).append(hotwords)
                return [types.SimpleNamespace(text=" Съешь же "), types.SimpleNamespace(text="ещё 😀 ")], None

        with stub_modules(faster_whisper={"WhisperModel": WhisperModel}), tempfile.TemporaryDirectory() as d:
            wav = os.path.join(d, "1.wav")
            write_wav(wav, [0] * 1600, 16000)
            provider = speech.load("whisper").Provider({"device": "cpu", "models_dir": d})
            self.assertEqual(provider.transcribe(wav, "ru-RU"), "Съешь же ещё 😀")
            provider = speech.load("whisper").Provider({"device": "cpu", "models_dir": d, "keyterms": "Konoha\n木ノ葉\n"})
            provider.transcribe(wav, "ja-JP")
        self.assertEqual(seen, {"model": "large-v3-turbo", "language": "ja", "hotwords": [None, "Konoha, 木ノ葉"]})


if __name__ == "__main__":
    unittest.main()
