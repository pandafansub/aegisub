"""OpenAI Whisper, run locally with faster-whisper (free, no account).

Settings:
    model  e.g. "large-v3-turbo" (default), "large-v3", "medium", "small";
           downloaded from Hugging Face on first use

Runs on NVIDIA GPUs (CUDA) or the CPU.
"""

import glob
import os

from . import parse_keyterms

VERSION = 2
# hotwords arrived in 1.0.2
_COMMON = ["faster-whisper>=1.0.2"]
REQUIREMENTS = {
    # CTranslate2 loads cuBLAS and cuDNN at run time
    "cuda": _COMMON + ["nvidia-cublas-cu12", "nvidia-cudnn-cu12==9.*"],
    "cpu": _COMMON,
}


def _load_cuda_libraries():
    """Make the CUDA libraries installed by pip findable"""
    try:
        import nvidia.cublas
        import nvidia.cudnn
    except ImportError:
        return
    for package in (nvidia.cublas, nvidia.cudnn):
        for base in package.__path__:
            if os.name == "nt":
                bin_dir = os.path.join(base, "bin")
                if os.path.isdir(bin_dir):
                    os.add_dll_directory(bin_dir)
                    os.environ["PATH"] = bin_dir + os.pathsep + os.environ.get("PATH", "")
            else:
                import ctypes
                for lib in sorted(glob.glob(os.path.join(base, "lib", "lib*.so*"))):
                    ctypes.CDLL(lib, mode=ctypes.RTLD_GLOBAL)


def _load_wav(path, rate=16000):
    """16-bit mono WAV -> float samples at Whisper's sample rate

    Read here rather than by faster-whisper, whose PyAV decoding breaks with
    new PyAV versions."""
    import wave
    import numpy as np
    with wave.open(path) as f:
        source_rate = f.getframerate()
        samples = np.frombuffer(f.readframes(f.getnframes()), dtype=np.int16).astype(np.float32) / 32768
    if source_rate == rate or not len(samples):
        return samples
    # Band-limited resampling: keep the frequencies below the new Nyquist
    length = round(len(samples) * rate / source_rate)
    spectrum = np.fft.rfft(samples)[:length // 2 + 1]
    return (np.fft.irfft(spectrum, length) * (length / len(samples))).astype(np.float32)


def _whisper_language(language):
    """BCP-47 code -> Whisper's ISO 639-1 code; None to detect it"""
    if language == "auto":
        return None
    code = language.split("-")[0].lower()
    return {"cmn": "zh", "yue": "zh"}.get(code, code)


class Provider:
    def __init__(self, settings):
        cuda = settings.get("device") == "cuda"
        if cuda:
            _load_cuda_libraries()
        from faster_whisper import WhisperModel

        threads = max(1, (os.cpu_count() or 2) // 2)
        self.model = WhisperModel(settings.get("model") or "large-v3-turbo",
                                  device="cuda" if cuda else "cpu",
                                  compute_type="float16" if cuda else "int8",
                                  cpu_threads=threads, num_workers=4,
                                  download_root=os.path.join(settings["models_dir"], "whisper"))
        # Put in the prompt of each 30 s window, cut beyond about 220 tokens
        self.hotwords = ", ".join(parse_keyterms(settings.get("keyterms"))) or None

    def transcribe(self, wav_path, language):
        segments, _ = self.model.transcribe(_load_wav(wav_path), language=_whisper_language(language), beam_size=5,
                                            condition_on_previous_text=False, hotwords=self.hotwords)
        return " ".join(segment.text.strip() for segment in segments)
