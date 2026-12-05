speech_files = ['__init__.py', 'elevenlabs.py', 'google.py', 'whisper.py']

# Copy files to build directory for testing purposes
foreach f: speech_files
    configure_file(input: f, output: '@PLAINNAME@', copy: true)
endforeach

install_data(speech_files, install_dir: dataroot / 'automation' / 'ai' / 'speech')
