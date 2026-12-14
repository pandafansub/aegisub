# Aegisub

Panda Fansub's build of Aegisub. It is based on arch1t3cht's fork at
[feature_12](https://github.com/arch1t3cht/Aegisub/releases/tag/feature_12), and everything
feature_12 includes is still here; see that release's notes for those features.

Downloads for Windows and Linux are on the [Releases](https://github.com/pandafansub/aegisub/releases) page.

## What's new

### Editing

- **Diacritic-insensitive search**: in Find/Replace, "cafe" finds "café". Check *Match diacritics*
  to tell them apart. Regular expressions are not affected.
- **File open dialogs** (video, audio, keyframes, timecodes, subtitles, styles, attachments)
  start in the open script's folder.

### Video

- **Rulers and guides**: the ruler button on the visual tools toolbar shows rulers in script
  coordinates.
  - Drag from a ruler onto the video to add a guide; drag a guide off the video to remove it.
  - Guides are saved in the script.
  - Their colour is set in *Preferences > Colours > Guides*.
  - The magnet button, below the tool buttons, snaps what you drag to the guides and to the
    edges and centre of the video. A line snaps by the edges and centre of its text, by its
    anchor or by both (*Preferences > Video > Snap lines by*); other handles snap themselves.
- **Drag tool**: when lines overlap, the selected line gets the click.
  - **Line Focus** mode (button on the Drag tool's toolbar) shows handles only for the selected
    lines.
  - In that mode, clicking the video never changes the selection.
- **VSync off on Windows and Linux**: removes freezes of up to ~0.6 s when using the visual tools (port of
  [TypesettingTools/Aegisub#748](https://github.com/TypesettingTools/Aegisub/pull/748)).
- **Subtitle render mode** (*Preferences > Advanced > Video*):
  - *Exact* (default) draws the subtitles at the video's resolution, as an encode would show them.
  - *Sharp* draws them at the size they are shown, so they stay sharp when zoomed in. It needs
    libass; other subtitles providers always use Exact.

### Audio

- **Audio > Auto Timer** creates empty lines timed from the silences in the audio.
  - The lines go at the start of the file, in time order, with the first style.
  - It works best on extracted vocals, and warns when the audio does not look like them.
  - It also splits at pauses that keep some breath or noise.
- **Split at the audio**: Ctrl+right-click on the audio, the Y key or the button on the audio
  toolbar splits the active line in two where the mouse is.
- **Advanced split mode** (button next to karaoke mode) splits a line into several.
  - Drag on the line to mark a part to drop; right-click one to remove it.
  - Enter replaces the line with the parts left.
- Where the text goes when splitting is set in *Preferences > Audio > Text when splitting lines*.

### Audio (AI)

- **Audio > Extract Vocals** separates the vocals from the loaded audio. The result is saved as
  `<name>.vocals.flac` next to the video and loaded.
  - Default: lightweight MDX-Net (ONNX) models, on the GPU through DirectML.
  - Optional: Roformer models through PyTorch (a ~3 GB download).
- **Audio > Speech to Text** (also in the grid's context menu) transcribes the selected lines.
  - You choose the spoken language each time, or *Automatic*.
  - It uses the loaded audio, so it can run on the extracted vocals.
  - **Whisper** (default): local and free, on an NVIDIA GPU (CUDA) or the CPU.
  - **Google Cloud Speech-to-Text v2**: needs a service account key and is billed by Google.
  - **ElevenLabs Speech to Text** (Scribe): needs an API key and is billed by ElevenLabs.
  - **Key terms**: with Whisper and ElevenLabs, a list of names and terms to recognise, one per
    line, kept for the next time.

The AI tools run in Aegisub's own Python 3.14: on Windows it comes with the installer, on Linux
and macOS it is downloaded on first use.

- On first use, each tool creates its own environment in the `ai` folder of the user folder
  (`%AppData%\Aegisub` on Windows, `~/.aegisub` on Linux, `~/Library/Application Support/Aegisub`
  on macOS) and downloads its packages and models.
- Device, models and the speech-to-text provider are set in *Preferences > AI*.

### Automation

- **`aegisub.process`**: a Lua module for running programs without a shell or a console window.
  - It provides `run`, `python`, `which` and `python_path`.
  - It captures stdout and stderr separately.
  - It can be cancelled from the progress dialog.
  - `python` runs Aegisub's Python, in an environment of its own in the user folder where scripts
    can install packages.
- **`aegisub.framerate()`** and **`aegisub.save_timecodes(path)`**: the frame rate of the open
  video (or loaded timecodes) for Lua scripts; see `automation/v4-docs/misc.txt`.
- **Pykara Templater** comes installed as a karaoke templater, alongside the built-in one
  ([pandafansub/pykara](https://github.com/pandafansub/pykara)). It installs Pykara on first use.
- **DependencyControl v0.9.1** is included in the installer, the portable zip, the AppImage and
  the macOS app. AppImage and macOS builds copy it into the user's automation folder on first
  run, where it can update itself.

### Command line

`aegisub-cli` runs macros and converts subtitles without opening Aegisub. It uses Aegisub's
settings, scripts and Python environment.

```sh
# List the macros that can run on a file
aegisub-cli macros subs.ass

# Run a macro and save the result to another file
aegisub-cli run subs.ass "Apply karaoke template" -o out.ass

# Run it on lines 1 to 5 only, saving over the input file
aegisub-cli run subs.ass "Strip tags" --lines 1-5 --in-place

# Answer the dialog a macro shows: fill its "prefix" field, then press "Apply"
# (add -v to see the fields and buttons of each dialog)
aegisub-cli run subs.ass "My Script/Add Prefix" --set prefix=">> " --button Apply -o out.ass

# Other tools
aegisub-cli convert subs.ass subs.srt          # the format follows the extension
aegisub-cli resample subs.ass 1920x1080 -o out.ass
aegisub-cli fonts subs.ass --zip fonts.zip     # copy the fonts the file uses
aegisub-cli vocals episode.mkv                 # writes episode.vocals.flac
aegisub-cli backup -o settings.zip             # settings, scripts, catalogs...
aegisub-cli restore settings.zip
```

See `aegisub-cli --help` for the options. `aegisub-cli.exe` is installed next to `aegisub.exe` and
is in the portable zip. It is only packaged for Windows; on Linux and macOS it is built as
`build/aegisub-cli` but not installed.

## Building on Windows

Prerequisites:

- Visual Studio 2022 or newer, or its Build Tools, with the *Desktop development with C++*
  workload
- Python 3, then `pip install meson ninja`
- Git: the version is generated from the repository's history and tags

For the installer only, on `PATH`:

- [Inno Setup 6](https://jrsoftware.org/isinfo.php)
- 7-Zip (`7z`)
- gettext (`msgfmt`)

From the *x64 Native Tools Command Prompt for VS*:

```bat
git clone https://github.com/pandafansub/aegisub.git
cd aegisub

meson setup build --buildtype=release -Ddefault_library=static -Dlocal_wx=true ^
  --force-fallback-for=zlib,harfbuzz,freetype2,fribidi,libpng,hunspell ^
  -Dfreetype2:harfbuzz=disabled -Dharfbuzz:freetype=disabled -Dharfbuzz:cairo=disabled ^
  -Dharfbuzz:glib=disabled -Dharfbuzz:gobject=disabled -Dharfbuzz:tests=disabled ^
  -Dharfbuzz:docs=disabled -Dharfbuzz:icu=disabled -Dfribidi:tests=false -Dfribidi:docs=false ^
  -Dlibass:fontconfig=disabled -Dffmpeg:libdav1d=enabled ^
  -Davisynth=enabled -Dbestsource=enabled -Dvapoursynth=enabled

meson compile -C build -j 4
meson test -C build "gtest main"
```

- The first setup downloads and builds every dependency, which takes a while.
- `-j 4` avoids MSVC's C1076 out-of-memory error on incremental builds.
- The executable is `build\aegisub.exe`.
- `meson compile -C build win-installer` builds the installer, `build\Aegisub-<version>.exe`. It
  downloads DependencyControl, Python, AviSynth+, VapourSynth and similar components.
- `meson compile -C build win-portable` builds the portable version,
  `build\aegisub-portable-64.zip`, with DependencyControl and Python. Build the installer first:
  the portable version reuses the files it downloads.

## Building on Linux/macOS

These are the steps the CI uses. On Ubuntu:

```sh
sudo apt-get install ninja-build build-essential libx11-dev libgtk-3-dev libegl-dev \
  libglu1-mesa-dev libfreetype6-dev pkg-config libfontconfig1-dev libass-dev libasound2-dev \
  libffms2-dev intltool libboost-all-dev libuchardet-dev libpulse-dev libopenal-dev \
  libxxhash-dev nasm
pip install meson

meson setup build --buildtype=release --prefix=/usr -Dlocal_wx=true --force-fallback-for=hunspell
meson compile -C build
meson test -C build "gtest main"
```

On macOS, with Homebrew:

```sh
brew install ninja libass zlib ffms2 fftw libpng pulseaudio
pip install meson

meson setup build --buildtype=release -Ddefault_library=static -Dbuild_osx_bundle=true \
  -Dlocal_boost=true -Dlocal_wx=true -Dvapoursynth=enabled --force-fallback-for=ffms2,hunspell
meson compile -C build
meson compile -C build osx-bundle      # build/Aegisub.app
meson compile -C build osx-build-dmg   # build/Aegisub-<version>.dmg
```

DependencyControl is downloaded during setup and bundled; pass `-Ddepctrl=disabled` to leave it out.

The tests of the Python helpers and of `aegisub-cli` run with:

```sh
python3 -m unittest discover -s tests/python
AEGISUB_CLI=build/aegisub-cli python3 -m unittest discover -s tests/cli
```

## License

The files in this repository are under GPL-compatible BSD-style licenses; see `LICENCE` and
each source file's header. Windows builds are GPLv2 because they include fftw3.
