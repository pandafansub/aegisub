"""Speech-to-text providers.

A provider is a module of this package, selected by its name, with:

    VERSION        bump to make existing installs reinstall REQUIREMENTS
    REQUIREMENTS   {device: [pip requirements]}, the
                   devices being "any", or "cuda" and "cpu" (see device_key
                   in aegisub_ai.py)
    class Provider:
        __init__(self, settings)
            settings: dict of strings, the provider's options from Aegisub's
            preferences plus "device" (a key of REQUIREMENTS),
            "models_dir" (where to keep downloaded models) and "keyterms"
            (words or phrases to bias the transcription towards, one per
            line; see parse_keyterms)
        transcribe(self, wav_path, language) -> str
            wav_path: one subtitle line's audio, 16-bit mono WAV
            language: a BCP-47 code such as "pt-BR", or "auto"
            Called from several threads at once.
"""

import importlib


def parse_keyterms(text):
    """One term per line, with spaces collapsed and repeats dropped"""
    return list(dict.fromkeys(filter(None, (" ".join(t.split()) for t in (text or "").splitlines()))))


def load(name):
    if not name.isidentifier():
        raise RuntimeError("Invalid speech-to-text provider: " + name)
    try:
        return importlib.import_module(__name__ + "." + name)
    except ModuleNotFoundError as e:
        if e.name == __name__ + "." + name:
            raise RuntimeError("Unknown speech-to-text provider: " + name)
        raise
