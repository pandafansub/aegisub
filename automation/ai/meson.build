# Copy files to build directory for testing purposes
ai_files = files(
    'aegisub_ai.py',
)

foreach f: ai_files
    configure_file(input: f, output: '@PLAINNAME@', copy: true)
endforeach
