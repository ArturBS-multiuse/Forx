# Windows x86-64 target

Forx has a native Windows x86-64 compiler and runtime.

The compiler emits PE/COFF executables through the MinGW-w64 toolchain. Forx-generated functions retain the compiler's internal System V x86-64 calling convention; windows_abi.h and windows_runtime_compat.c provide explicit boundaries to the Microsoft x64 ABI used by the Windows CRT and WinSock.

The target includes Windows implementations for:

- conservative garbage collection and per-thread exception/defer state;
- filesystem handles and file I/O;
- worker containers and callbacks;
- WinSock networking plus the OpenSSL-backed TLS/HTTP/WebSocket runtime;
- project management, process creation, user configuration, and Windows command shortcuts.

The Windows CI workflow builds the PE/COFF compiler, builds every runtime archive, checks imported-source module syntax, and executes native Windows programs. The release workflow publishes the compiler and runtime archives under bin/windows_x86_64/.

Build requirements are MinGW-w64 UCRT64 GCC/G++, binutils, WinPthreads, and OpenSSL development libraries. The release compiler and generated Forx programs are linked statically against the MinGW/OpenSSL libraries where supported. Windows UCRT and standard Win32 system libraries remain operating-system dependencies.
