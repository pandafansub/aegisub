project('zlib', 'c', version: '1.3.1', license: 'Zlib')

cc = meson.get_compiler('c')

args = []
if cc.get_argument_syntax() == 'msvc'
    args += ['-D_CRT_SECURE_NO_DEPRECATE', '-D_CRT_NONSTDC_NO_DEPRECATE']
elif cc.has_header('unistd.h')
    args += '-DHAVE_UNISTD_H'
endif

# Static, as it is not installed
zlib = static_library('z',
    'adler32.c', 'compress.c', 'crc32.c', 'deflate.c', 'gzclose.c', 'gzlib.c',
    'gzread.c', 'gzwrite.c', 'infback.c', 'inffast.c', 'inflate.c', 'inftrees.c',
    'trees.c', 'uncompr.c', 'zutil.c',
    c_args: args,
    pic: true)

zlib_dep = declare_dependency(link_with: zlib, include_directories: include_directories('.'))
meson.override_dependency('zlib', zlib_dep)
