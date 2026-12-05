hunspell_sources = files([
    'affentry.cxx',
    'affixmgr.cxx',
    'csutil.cxx',
    'filemgr.cxx',
    'hashmgr.cxx',
    'hunspell.cxx',
    'hunspelltrace.cxx',
    'hunzip.cxx',
    'phonet.cxx',
    'replist.cxx',
    'suggestmgr.cxx',
])

# Static, as it is not installed
compile_args = ['-DHUNSPELL_STATIC']

hunspell = static_library('hunspell', hunspell_sources,
                          cpp_args: compile_args)

inc = include_directories('.')
