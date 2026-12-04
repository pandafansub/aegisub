subdir('ai')
subdir('include')
subdir('vapoursynth')

automation_dir = dataroot / 'automation'

install_data(
    'autoload/cleantags-autoload.lua',
    'autoload/karaoke-auto-leadin.lua',
    'autoload/kara-templater.lua',
    'autoload/macro-1-edgeblur.lua',
    'autoload/macro-2-mkfullwitdh.lua',
    'autoload/pykara.lua',
    'autoload/select-overlaps.moon',
    'autoload/strip-tags.lua',
    install_dir: automation_dir / 'autoload')

install_data(
    'demos/future-windy-blur.lua',
    'demos/raytracer.lua',
    'demos/raytracer-test1.ass',
    install_dir: automation_dir / 'demos')

install_data(
    'include/cleantags.lua',
    'include/clipboard.lua',
    'include/karaskel-auto4.lua',
    'include/karaskel.lua',
    'include/lfs.lua',
    'include/moonscript.lua',
    'include/re.lua',
    'include/unicode.lua',
    'include/unicode-monkeypatch.lua',
    'include/utils-auto4.lua',
    'include/utils.lua',
    install_dir: automation_dir / 'include')

install_data(
    'include/aegisub/argcheck.moon',
    'include/aegisub/clipboard.lua',
    'include/aegisub/ffi.moon',
    'include/aegisub/lfs.moon',
    'include/aegisub/re.moon',
    'include/aegisub/unicode.moon',
    'include/aegisub/util.moon',
    install_dir: automation_dir / 'include' / 'aegisub')

install_data(
    'vapoursynth/aegisub_vs.py',
    install_dir: automation_dir / 'vapoursynth')

install_data(
    'ai/aegisub_ai.py',
    install_dir: automation_dir / 'ai')

install_data(
    'ai/speech/__init__.py',
    'ai/speech/google.py',
    'ai/speech/whisper.py',
    install_dir: automation_dir / 'ai' / 'speech')

# DependencyControl, copied into the user's automation folder on first run
# (the Windows installer installs it there itself)
if host_machine.system() != 'windows'
    subproject('depctrl', required: get_option('depctrl'),
               default_options: ['install_dir=' + dataroot / 'depctrl'])
endif
