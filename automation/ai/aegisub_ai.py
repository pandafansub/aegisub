"""Helper process for Aegisub's AI features.

Aegisub runs this script and reads one JSON object per line from its
standard output:

    {"message": str}                 status text for the progress dialog
    {"progress": n, "total": m}      progress bar position
    {"indeterminate": true}          progress of unknown length
    {"log": str}                     a line for the dialog's log
    {"result": {...}}                the command's result
    {"error": str}                   the command failed

Everything else libraries print goes to standard error.

Commands:
    setup FEATURE --root DIR [--device auto|gpu|cpu]
        Make sure FEATURE's packages are installed, in a virtual environment
        in DIR/envs/FEATURE created with the interpreter running this script
        (Aegisub's own Python). Result: {"python": the interpreter to run
        FEATURE with}.
    separate --input WAV --output FILE --model NAME --root DIR [--duration S] [--device ...]
        Extract the vocals of WAV into FILE (run with setup's interpreter).
        .onnx models (MDX-Net) need the "separation" feature, the others
        (Roformer) the "roformer" one.
    transcribe --provider NAME --clips DIR --root DIR [--language CODE|auto] [--device ...]
               [--setting KEY=VALUE ...]
        Transcribe every DIR/<id>.wav with a provider of the speech package
        (run with the interpreter of setup's "speech-NAME" feature).
        Result: {"texts": {id: text}}; clips that failed are left out.

Features:
    separation  MDX-Net models run with ONNX Runtime (DirectML on Windows).
                Small download, processes the audio in blocks.
    roformer    Any model audio-separator supports, run with PyTorch.
                Better quality, ~3 GB download.
    speech-NAME The packages of the speech-to-text provider NAME.
"""

import argparse
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import traceback
import urllib.request
from concurrent.futures import ThreadPoolExecutor, as_completed

try:
    import numpy as np  # only in the separation environment
except ImportError:
    np = None

# The protocol owns the real standard output
_protocol = sys.stdout
sys.stdout = sys.stderr


def emit(**fields):
    _protocol.write(json.dumps(fields) + "\n")
    _protocol.flush()


def status(message):
    """A message for a step whose progress is unknown"""
    emit(message=message)
    emit(indeterminate=True)


# Bump a feature's version to make existing installs reinstall it
# packages: device -> pip requirements
FEATURES = {
    "separation": {
        "version": 1,
        "packages": {
            "dml": ["onnxruntime-directml", "numpy", "imageio-ffmpeg"],
            "cpu": ["onnxruntime", "numpy", "imageio-ffmpeg"],
        },
    },
    "roformer": {
        "version": 1,
        "torch": True,
        "packages": {
            # audioread: imported by audio-separator, no longer pulled in by librosa 1.0
            # soxr<1.2: 1.2 rejects the integer sample rates librosa 1.0 passes when resampling
            "cuda": ["audio-separator[gpu]", "audioread", "soxr<1.2", "imageio-ffmpeg"],
            "cpu": ["audio-separator[cpu]", "audioread", "soxr<1.2", "imageio-ffmpeg"],
        },
    },
}

TORCH_INDEX = "https://download.pytorch.org/whl/"
# PyTorch's CUDA builds, newest first: (minimum CUDA version of the driver, index)
CUDA_INDEXES = [((13, 2), "cu132"), ((13, 0), "cu130"), ((12, 8), "cu128"), ((12, 6), "cu126")]

UVR_MODELS = "https://github.com/TRvlvr/model_repo/releases/download/all_public_uvr_models/"
# MDX-Net models Aegisub offers: (FFT size, output gain), from UVR's model data
MDX_MODELS = {
    "Kim_Vocal_2.onnx": (7680, 1.009),
    "UVR-MDX-NET-Voc_FT.onnx": (7680, 1.021),
}


def feature_spec(feature):
    if feature.startswith("speech-"):
        import speech
        provider = speech.load(feature[len("speech-"):])
        return {"version": provider.VERSION, "packages": provider.REQUIREMENTS}
    if feature not in FEATURES:
        raise RuntimeError("Unknown feature: " + feature)
    return FEATURES[feature]


def torch_index(device):
    """The PyTorch index matching the device and, for CUDA, the driver"""
    if device != "cuda":
        return TORCH_INDEX + "cpu"
    try:
        out = subprocess.run(["nvidia-smi"], capture_output=True, text=True, errors="replace").stdout
        m = re.search(r"CUDA (?:UMD )?Version:\s*(\d+)\.(\d+)", out)
        driver = (int(m.group(1)), int(m.group(2))) if m else (0, 0)
    except OSError:
        driver = (0, 0)
    for minimum, index in CUDA_INDEXES:
        if driver >= minimum:
            return TORCH_INDEX + index
    return TORCH_INDEX + CUDA_INDEXES[-1][1]


def installed_versions(python, packages):
    """Installed versions of the packages that are installed, as pip constraints"""
    code = ("import importlib.metadata as m, sys\n"
            "for p in sys.argv[1:]:\n"
            "    try: print('%s==%s' % (p, m.version(p)))\n"
            "    except m.PackageNotFoundError: pass\n")
    out = subprocess.run([python, "-c", code] + packages, capture_output=True, text=True, check=True).stdout
    return out.split()


def env_dir(root, feature):
    return os.path.join(root, "envs", feature)


def env_python(env):
    if os.name == "nt":
        return os.path.join(env, "Scripts", "python.exe")
    return os.path.join(env, "bin", "python")


def env_is_current(env):
    """Was the environment made by this interpreter? An environment left by
    another Python, or by an interrupted setup, is made again"""
    cfg = {}
    try:
        with open(os.path.join(env, "pyvenv.cfg")) as f:
            for line in f:
                key, _, value = line.partition("=")
                cfg[key.strip()] = value.strip()
    except OSError:
        return False
    base = getattr(sys, "_base_executable", sys.executable)
    norm = lambda p: os.path.normcase(os.path.normpath(p))
    version = cfg.get("version", "")
    return (norm(cfg.get("home", "")) == norm(os.path.dirname(base))
            and version.startswith("%d.%d." % sys.version_info[:2]))


def device_key(feature, device):
    """The package set of a feature to use for the Device preference: one of
    "dml" (DirectML, any DirectX 12 GPU), "cuda" (NVIDIA), "cpu" and "any",
    depending on the sets the feature has"""
    devices = feature_spec(feature)["packages"]
    gpu = (device or "auto").lower() in ("auto", "gpu", "cuda")
    if "dml" in devices and gpu and os.name == "nt":
        return "dml"
    if "cuda" in devices and gpu and shutil.which("nvidia-smi"):
        return "cuda"
    return "cpu" if "cpu" in devices else "any"


class NoBuildError(RuntimeError):
    """pip found no build of a package for this Python version"""


def run_pip(python, args, message):
    """Run pip, reporting its download progress and output"""
    status(message)
    # --prefer-binary: an older version with a build over compiling a newer one
    base = [python, "-m", "pip", "install", "--disable-pip-version-check", "--no-input", "--prefer-binary"]
    for progress_bar in ("raw", "off"):
        proc = subprocess.Popen(base + ["--progress-bar", progress_bar] + args,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding="utf-8", errors="replace")
        output = []
        downloading = False
        for line in proc.stdout:
            line = line.rstrip()
            # --progress-bar raw prints "Progress <done> of <total>"
            parts = line.split()
            if len(parts) == 4 and parts[0] == "Progress" and parts[2] == "of":
                done, total = int(parts[1]), int(parts[3])
                emit(progress=done, total=total)
                downloading = done < total
                if not downloading:
                    emit(indeterminate=True)
            elif line:
                # Building or installing between and after the downloads
                if downloading:
                    downloading = False
                    emit(indeterminate=True)
                output.append(line)
                emit(log=line)
        if proc.wait() == 0:
            return
        # Older pip versions don't have the raw progress bar
        if progress_bar == "raw" and any("invalid choice" in l for l in output):
            continue
        # pip says "no matching distribution" also when it cannot reach the index
        offline = [l for l in output if "connection broken" in l or "NewConnectionError" in l
                   or "Could not fetch URL" in l or "Tunnel connection failed" in l]
        if offline:
            raise RuntimeError("pip could not download the packages. Check the internet connection "
                               "(and the proxy, if there is one):\n" + offline[-1])
        missing = [l for l in output if "No matching distribution found" in l]
        if missing:
            raise NoBuildError("\n".join(missing))
        raise RuntimeError("pip failed:\n" + "\n".join(output[-15:]))


def setup(args):
    spec = feature_spec(args.feature)
    device = device_key(args.feature, args.device)
    env = env_dir(args.root, args.feature)
    python = env_python(env)
    marker = os.path.join(env, ".aegisub")
    wanted = "%d:%s" % (spec["version"], device)

    installed = ""
    if os.path.exists(marker):
        with open(marker) as f:
            installed = f.read().strip()
    current = env_is_current(env)
    if current and installed == wanted:
        emit(result={"python": python})
        return

    # The device's packages replace the other device's ones (CPU and CUDA
    # PyTorch, onnxruntime and onnxruntime-directml), so an environment
    # switching devices starts over
    if os.path.exists(env) and (not current or (installed and installed.split(":")[-1] != device)):
        status("Recreating the Python environment...")
        shutil.rmtree(env)

    if not os.path.exists(python):
        status("Creating the Python environment...")
        subprocess.run([sys.executable, "-m", "venv", env], check=True, stdout=subprocess.DEVNULL)

    packages = spec["packages"][device]
    try:
        extra = []
        if spec.get("torch"):
            index = torch_index(device)
            run_pip(python, ["torch", "torchvision", "--index-url", index],
                    "Downloading PyTorch (%s). This only happens once and can take a while..." % device.upper())
            # Pin the installed PyTorch: PyPI's builds are newer but CPU-only on
            # Windows, and pip would happily replace the CUDA build with them
            constraints = os.path.join(args.root, "torch-constraints.txt")
            with open(constraints, "w") as f:
                f.write("\n".join(installed_versions(python, ["torch", "torchvision", "torchaudio"])) + "\n")
            extra = ["-c", constraints, "--extra-index-url", index]
        if packages:
            run_pip(python, packages + extra, "Installing the packages for %s..." % args.feature)
    except NoBuildError as e:
        raise RuntimeError("The packages this tool needs have no build for Python %d.%d (%s):\n%s"
                           % (sys.version_info[0], sys.version_info[1], platform.machine(), e))

    if args.feature == "roformer":
        # audio-separator insists on an ffmpeg executable in PATH; separate() adds this folder
        bin_dir = os.path.join(args.root, "bin")
        os.makedirs(bin_dir, exist_ok=True)
        exe = "ffmpeg.exe" if os.name == "nt" else "ffmpeg"
        subprocess.run([python, "-c", "import imageio_ffmpeg, shutil, sys; "
                        "shutil.copy(imageio_ffmpeg.get_ffmpeg_exe(), sys.argv[1])",
                        os.path.join(bin_dir, exe)], check=True)

    with open(marker, "w") as f:
        f.write(wanted)
    emit(result={"python": python})


def lower_priority():
    """Leave the CPU to Aegisub and the rest of the system; child processes inherit it"""
    try:
        if os.name == "nt":
            import ctypes
            BELOW_NORMAL_PRIORITY_CLASS = 0x4000
            kernel32 = ctypes.windll.kernel32
            kernel32.SetPriorityClass(kernel32.GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS)
        else:
            os.nice(10)
    except Exception:
        pass


def worker_threads():
    return max(1, (os.cpu_count() or 2) // 2)


def download(url, path, message):
    """Download url to path with progress, unless it's already there"""
    if os.path.exists(path):
        return
    status(message)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    part = path + ".part"

    def hook(blocks, block_size, total):
        if total > 0:
            emit(progress=min(blocks * block_size, total), total=total)

    urllib.request.urlretrieve(url, part, hook)
    os.replace(part, path)


class MdxNet:
    """MDX-Net inference with ONNX Runtime and numpy, a block of ~6 s at a time"""
    RATE = 44100
    HOP = 1024

    def __init__(self, model_path, device):
        import onnxruntime as ort
        self.n_fft, self.compensate = MDX_MODELS[os.path.basename(model_path)]

        options = ort.SessionOptions()
        options.intra_op_num_threads = worker_threads()
        options.inter_op_num_threads = 1
        providers = ["CPUExecutionProvider"]
        if device == "dml" and "DmlExecutionProvider" in ort.get_available_providers():
            # DirectML doesn't support memory patterns or parallel execution
            options.enable_mem_pattern = False
            options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
            providers.insert(0, "DmlExecutionProvider")
        self.session = ort.InferenceSession(model_path, options, providers=providers)
        self.provider = self.session.get_providers()[0]

        model_input = self.session.get_inputs()[0]
        self.input_name = model_input.name
        self.dim_f, self.dim_t = model_input.shape[2], model_input.shape[3]
        self.n_bins = self.n_fft // 2 + 1
        self.chunk = self.HOP * (self.dim_t - 1)
        self.trim = self.n_fft // 2

        # torch.stft's periodic Hann window, and its squares overlapped, which istft divides by
        self.window = (0.5 - 0.5 * np.cos(2 * np.pi * np.arange(self.n_fft) / self.n_fft)).astype(np.float32)
        self.envelope = np.maximum(self.overlap_add(np.tile(self.window ** 2, (self.dim_t, 1))), 1e-8)

    def stft(self, x):
        padded = np.pad(x, ((0, 0), (self.trim, self.trim)), mode="reflect")
        frames = np.lib.stride_tricks.sliding_window_view(padded, self.n_fft, axis=-1)[:, ::self.HOP]
        spec = np.fft.rfft(frames * self.window, axis=-1)[:, :, :self.dim_f]  # [channel, time, freq]
        spec = spec.transpose(0, 2, 1)
        # [1, (left re, left im, right re, right im), freq, time]
        out = np.stack([spec[0].real, spec[0].imag, spec[1].real, spec[1].imag])[None].astype(np.float32)
        out[:, :, :3] = 0
        return out

    def overlap_add(self, frames):
        """[..., time, n_fft] frames -> [..., chunk] samples, without the centring padding"""
        out = np.zeros(frames.shape[:-2] + (self.n_fft + self.HOP * (self.dim_t - 1),), dtype=np.float32)
        for t in range(self.dim_t):
            out[..., t * self.HOP:t * self.HOP + self.n_fft] += frames[..., t, :]
        return out[..., self.trim:self.trim + self.chunk]

    def istft(self, x):
        x = x[0]
        spec = np.zeros((2, self.n_bins, self.dim_t), dtype=np.complex64)
        spec[0, :self.dim_f] = x[0] + 1j * x[1]
        spec[1, :self.dim_f] = x[2] + 1j * x[3]
        frames = np.fft.irfft(spec.transpose(0, 2, 1), n=self.n_fft, axis=-1) * self.window
        return self.overlap_add(frames) / self.envelope

    def run(self, chunk):
        spec = self.stft(chunk)
        return self.istft(self.session.run(None, {self.input_name: spec})[0]) * self.compensate

    def separate(self, read, write, total_samples):
        """Stream the audio from read(n) (a [2, <=n] array, empty at the end) to write(array)

        Blocks overlap by a quarter and are cross-faded; the first block starts
        trim samples early so its unreliable edge falls before the audio."""
        chunk, trim = self.chunk, self.trim
        step = chunk * 3 // 4
        fade = np.hanning(chunk).astype(np.float32)
        blocks = -(-(trim + total_samples) // step) if total_samples else 0

        pending = np.zeros((2, trim), dtype=np.float32)  # input from position start
        acc = np.zeros((2, chunk), dtype=np.float32)
        weight = np.zeros(chunk, dtype=np.float32)
        start = 0
        length = 0  # samples read so far
        eof = False
        index = 0
        while True:
            while not eof and pending.shape[1] < chunk:
                data = read(chunk)
                if data.shape[1] == 0:
                    eof = True
                else:
                    length += data.shape[1]
                    pending = np.concatenate([pending, data], axis=1)
            block = pending[:, :chunk]
            if block.shape[1] < chunk:
                block = np.pad(block, ((0, 0), (0, chunk - block.shape[1])))

            acc += self.run(block) * fade
            weight += fade
            index += 1
            if blocks:
                emit(progress=min(index, blocks), total=blocks)

            # Nothing after this block reaches [start, start + step)
            done = acc[:, :step] / np.maximum(weight[:step], 1e-8)
            begin = max(start, trim)
            end = start + step
            if eof:
                end = min(end, trim + length)
            if end > begin:
                write(np.clip(done[:, begin - start:end - start], -1, 1))
            if eof and start + step >= trim + length:
                return

            acc = np.concatenate([acc[:, step:], np.zeros((2, step), dtype=np.float32)], axis=1)
            weight = np.concatenate([weight[step:], np.zeros(step, dtype=np.float32)])
            pending = pending[:, step:]
            start += step


def replace_output(path, output):
    try:
        os.replace(path, output)
    except PermissionError:
        raise RuntimeError("%s could not be replaced: it is open in another program. "
                           "Close it there and extract the vocals again." % output)


def separate_mdx(args, model_path):
    import imageio_ffmpeg

    if os.path.basename(model_path) not in MDX_MODELS:
        raise RuntimeError("Unknown model: " + args.model)
    download(UVR_MODELS + os.path.basename(model_path), model_path, "Downloading the model (only once)...")
    status("Loading the model...")
    model = MdxNet(model_path, device_key("separation", args.device))
    emit(log="Running on " + model.provider)

    total = round(args.duration * MdxNet.RATE)
    ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
    decoder = subprocess.Popen([ffmpeg, "-v", "error", "-nostdin", "-i", args.input,
                                "-f", "f32le", "-ac", "2", "-ar", str(MdxNet.RATE), "-"],
                               stdin=subprocess.DEVNULL, stdout=subprocess.PIPE)
    part = args.output + ".part"
    encoder = subprocess.Popen([ffmpeg, "-v", "error", "-y", "-f", "f32le", "-ac", "2", "-ar", str(MdxNet.RATE),
                                "-i", "-", "-c:a", "flac", "-sample_fmt", "s16", "-f", "flac", part],
                               stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)

    def read(n):
        data = decoder.stdout.read(n * 8)
        data = data[:len(data) // 8 * 8]
        return np.frombuffer(data, dtype=np.float32).reshape(-1, 2).T

    def write(samples):
        encoder.stdin.write(np.ascontiguousarray(samples.T, dtype=np.float32).tobytes())

    try:
        emit(message="Extracting the vocals...")
        model.separate(read, write, total)
        encoder.stdin.close()
        if encoder.wait() != 0 or decoder.wait() != 0:
            raise RuntimeError("ffmpeg failed to convert the audio")
        replace_output(part, args.output)
    finally:
        for proc in (decoder, encoder):
            if proc.poll() is None:
                proc.kill()
        if os.path.exists(part):
            os.remove(part)


def install_tqdm_hook():
    """Report every tqdm progress bar (model download, inference) as protocol messages"""
    try:
        import tqdm
    except ImportError:
        return
    import tqdm.auto
    import tqdm.std

    class Progress(tqdm.std.tqdm):
        def __init__(self, *args, **kwargs):
            kwargs["file"] = sys.stderr
            kwargs["mininterval"] = 0.25
            super().__init__(*args, **kwargs)

        def display(self, msg=None, pos=None):
            if self.total:
                emit(progress=int(self.n), total=int(self.total))
            return True

    tqdm.tqdm = tqdm.std.tqdm = tqdm.auto.tqdm = Progress


def separate_torch(args, models_dir):
    device = device_key("roformer", args.device)
    if device == "cpu":
        os.environ["CUDA_VISIBLE_DEVICES"] = ""
    # The ffmpeg copied by setup
    os.environ["PATH"] = os.path.join(args.root, "bin") + os.pathsep + os.environ.get("PATH", "")
    install_tqdm_hook()

    status("Loading the model (downloaded on first use)...")
    import torch
    torch.set_num_threads(worker_threads())
    if device == "cuda" and torch.cuda.is_available():
        # Leave video memory to the rest of the system
        torch.cuda.set_per_process_memory_fraction(0.6)
    from audio_separator.separator import Separator

    out_dir = tempfile.mkdtemp(prefix="aegisub-vocals-", dir=os.path.dirname(os.path.abspath(args.output)))
    try:
        # chunk_duration: long files are split and processed a minute at a time,
        # instead of loading and resampling the whole file in memory
        separator = Separator(output_dir=out_dir, model_file_dir=models_dir, output_format="FLAC",
                              output_single_stem="Vocals", chunk_duration=60)
        separator.load_model(model_filename=args.model)

        emit(message="Extracting the vocals...")
        files = [os.path.join(out_dir, f) for f in separator.separate(args.input)]
        vocals = [f for f in files if "vocals" in os.path.basename(f).lower()] or files
        if not vocals:
            raise RuntimeError("The model produced no output")
        replace_output(vocals[0], args.output)
    finally:
        shutil.rmtree(out_dir, ignore_errors=True)


def separate(args):
    lower_priority()
    models_dir = os.path.join(args.root, "models")
    if args.model.lower().endswith(".onnx"):
        separate_mdx(args, os.path.join(models_dir, args.model))
    else:
        separate_torch(args, models_dir)


def transcribe(args):
    import speech
    lower_priority()
    install_tqdm_hook()
    settings = dict(s.split("=", 1) for s in args.setting)
    settings["device"] = device_key("speech-" + args.provider, args.device)
    settings["models_dir"] = os.path.join(args.root, "models")
    clips = sorted(f[:-4] for f in os.listdir(args.clips) if f.lower().endswith(".wav"))

    status("Starting %s (the first time can take a while)..." % args.provider)
    provider = speech.load(args.provider).Provider(settings)

    emit(message="Transcribing...")
    emit(progress=0, total=len(clips))
    texts, errors = {}, []
    with ThreadPoolExecutor(max_workers=4) as pool:
        jobs = {pool.submit(provider.transcribe, os.path.join(args.clips, clip + ".wav"), args.language): clip
                for clip in clips}
        for job in as_completed(jobs):
            clip = jobs[job]
            try:
                text = texts[clip] = job.result()
                if not text.strip():
                    emit(log="Line %s: no speech was recognized" % clip)
            except Exception as e:
                traceback.print_exc()
                errors.append(str(e) or type(e).__name__)
                emit(log="Line %s: %s" % (clip, errors[-1]))
            emit(progress=len(texts) + len(errors), total=len(clips))
    if errors and not texts:
        raise RuntimeError(errors[0])
    empty = sum(1 for text in texts.values() if not text.strip())
    summary = "Transcribed %d of %d lines" % (len(texts) - empty, len(clips))
    if empty:
        summary += "; %d without recognized speech" % empty
    if errors:
        summary += "; %d failed" % len(errors)
    emit(message=summary)
    emit(log=summary)
    emit(result={"texts": texts})


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="command", required=True)

    p = commands.add_parser("setup")
    p.add_argument("feature")
    p.add_argument("--root", required=True)
    p.add_argument("--device", default="auto")
    p.set_defaults(func=setup)

    p = commands.add_parser("separate")
    p.add_argument("--input", required=True)
    p.add_argument("--output", required=True)
    p.add_argument("--duration", type=float, default=0, help="seconds, for the progress bar")
    p.add_argument("--model", required=True)
    p.add_argument("--root", required=True)
    p.add_argument("--device", default="auto")
    p.set_defaults(func=separate)

    p = commands.add_parser("transcribe")
    p.add_argument("--provider", required=True)
    p.add_argument("--clips", required=True)
    p.add_argument("--language", default="auto")
    p.add_argument("--setting", action="append", default=[])
    p.add_argument("--root", required=True)
    p.add_argument("--device", default="auto")
    p.set_defaults(func=transcribe)

    args = parser.parse_args()
    try:
        args.func(args)
    except Exception as e:
        traceback.print_exc()
        emit(error=str(e) or type(e).__name__)
        sys.exit(1)


if __name__ == "__main__":
    main()
