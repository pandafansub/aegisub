"""Speech-to-text providers.

A provider is a module of this package, selected by its name, with:

    VERSION        bump to make existing installs reinstall REQUIREMENTS
    REQUIREMENTS   {pip requirement: module it provides}
    class Provider:
        __init__(self, settings)
            settings: the provider's options from Aegisub's preferences, as
            a dict of strings
        transcribe(self, wav_path, language) -> str
            wav_path: one subtitle line's audio, 16-bit mono WAV
            language: a BCP-47 code such as "pt-BR", or "auto"
            Called from several threads at once.
"""

import importlib


def load(name):
    if not name.isidentifier():
        raise RuntimeError("Invalid speech-to-text provider: " + name)
    try:
        return importlib.import_module(__name__ + "." + name)
    except ModuleNotFoundError as e:
        if e.name == __name__ + "." + name:
            raise RuntimeError("Unknown speech-to-text provider: " + name)
        raise
