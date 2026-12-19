# Windows x86-64 binaries

This directory contains the generated native Windows x86-64 compiler and runtime archives:

- forx.exe
- libforx_gc_runtime.a
- libforx_fs_runtime.a
- libforx_container_runtime.a
- libforx_net_runtime.a
- libforx_windows_compat.a

The Windows release workflow builds and commits these files from src/windows_x86_64/. They are PE/COFF/MinGW-w64 artifacts and must never be replaced with Linux ELF binaries.
