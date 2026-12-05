# Copy files to build directory for testing purposes
configure_file(input: 'aegisub_ai.py', output: '@PLAINNAME@', copy: true)
install_data('aegisub_ai.py', install_dir: dataroot / 'automation' / 'ai')

subdir('speech')
