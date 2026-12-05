# Built as BestSource R8 builds its libp2p submodule
project('libp2p', 'cpp', default_options: ['cpp_std=c++17'])

p2p_args = []
if host_machine.cpu_family().startswith('x86')
    p2p_args += ['-DP2P_SIMD']
endif

libs = [static_library('p2p_main',
    files(
        'p2p_api.cpp',
        'v210.cpp',
        'simd/cpuinfo_x86.cpp',
        'simd/p2p_simd.cpp',
    ),
    cpp_args: p2p_args,
    gnu_symbol_visibility: 'hidden',
)]

if host_machine.cpu_family().startswith('x86')
    libs += static_library('p2p_sse41', files('simd/p2p_sse41.cpp'),
        cpp_args: p2p_args + ['-msse4.1'],
        gnu_symbol_visibility: 'hidden',
    )
endif

libp2p_dep = declare_dependency(
    include_directories: include_directories('.'),
    link_with: libs,
)
