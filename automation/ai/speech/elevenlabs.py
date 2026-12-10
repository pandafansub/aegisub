"""ElevenLabs Speech to Text (Scribe), authenticated with an API key.

Settings:
    model      "scribe_v2" (default) or "scribe_v3"
    keyterms   comma-separated words or phrases to bias the transcription towards

The API key comes in ELEVENLABS_API_KEY, which Aegisub sets from its
preferences, so that it is not in the command line.
"""

import os

VERSION = 2
# keyterms arrived in 2.29
REQUIREMENTS = {"any": ["elevenlabs>=2.29"]}

# Above this, ElevenLabs bills each request, that is each line, as at least 20 seconds
MAX_KEYTERMS = 100


def parse_keyterms(text):
    """Comma-separated terms, with spaces collapsed and repeats dropped"""
    terms = list(dict.fromkeys(filter(None, (" ".join(t.split()) for t in (text or "").split(",")))))
    if len(terms) > MAX_KEYTERMS:
        raise RuntimeError("%d key terms is more than %d, above which ElevenLabs bills each line as at least "
                           "20 seconds." % (len(terms), MAX_KEYTERMS))
    return terms


class Provider:
    def __init__(self, settings):
        from elevenlabs.client import ElevenLabs
        from elevenlabs.core.api_error import ApiError

        # Copying the key from the website often brings spaces or a line break
        key = os.environ.get("ELEVENLABS_API_KEY", "").strip()
        if not key:
            raise RuntimeError("Enter your ElevenLabs API key in Preferences > AI.")
        self.client = ElevenLabs(api_key=key)
        self.model = settings.get("model") or "scribe_v2"
        self.keyterms = parse_keyterms(settings.get("keyterms"))
        self.ApiError = ApiError

    def transcribe(self, wav_path, language):
        options = {"model_id": self.model, "tag_audio_events": False, "timestamps_granularity": "none"}
        if language and language != "auto":
            # BCP-47 to ISO-639: "pt-BR" -> "pt"
            options["language_code"] = language.split("-")[0].lower()
        if self.keyterms:
            options["keyterms"] = self.keyterms
        try:
            with open(wav_path, "rb") as f:
                result = self.client.speech_to_text.convert(file=f, **options)
        except self.ApiError as e:
            detail = e.body.get("detail", e.body) if isinstance(e.body, dict) else e.body
            status = detail.get("status", "") if isinstance(detail, dict) else ""
            if isinstance(detail, dict):
                detail = detail.get("message", detail)
            if status == "missing_permissions":
                raise RuntimeError("The ElevenLabs API key does not allow Speech to Text (%s). Enable it "
                                   "for the key in ElevenLabs' API key settings." % detail)
            if e.status_code == 401 or "API key" in str(detail):
                raise RuntimeError("ElevenLabs did not accept the API key in Preferences > AI: %s" % detail)
            raise RuntimeError("ElevenLabs answered %s: %s" % (e.status_code, detail))
        return (result.text or "").strip()
