"""Google Cloud Speech-to-Text (API v2), authenticated with a service account key.

Settings:
    credentials  path of the service account's JSON key; its project is used
    location     API region, e.g. "us", "eu" or "global" (default "us")
    model        e.g. "chirp_3" (default), "chirp_2", "long", "short"

Synchronous recognition: lines up to 60 seconds. "auto" language detection
needs a model that supports it, such as chirp_3.
"""

VERSION = 1
REQUIREMENTS = {"any": {"google-cloud-speech": "google.cloud.speech_v2"}}


class Provider:
    def __init__(self, settings):
        from google.api_core.client_options import ClientOptions
        from google.cloud.speech_v2 import SpeechClient
        from google.cloud.speech_v2.types import cloud_speech
        from google.oauth2 import service_account

        key = settings.get("credentials")
        if not key:
            raise RuntimeError("Choose the service account key (JSON) of your Google Cloud project "
                               "in Preferences > AI.")
        credentials = service_account.Credentials.from_service_account_file(key)
        location = settings.get("location") or "us"
        options = None if location == "global" else ClientOptions(api_endpoint=location + "-speech.googleapis.com")
        self.client = SpeechClient(credentials=credentials, client_options=options)
        self.recognizer = "projects/%s/locations/%s/recognizers/_" % (credentials.project_id, location)
        self.model = settings.get("model") or "chirp_3"
        self.types = cloud_speech

    def transcribe(self, wav_path, language):
        types = self.types
        with open(wav_path, "rb") as f:
            content = f.read()
        config = types.RecognitionConfig(auto_decoding_config=types.AutoDetectDecodingConfig(),
                                         language_codes=[language], model=self.model)
        response = self.client.recognize(request=types.RecognizeRequest(
            recognizer=self.recognizer, config=config, content=content))
        return " ".join(r.alternatives[0].transcript.strip() for r in response.results if r.alternatives)
