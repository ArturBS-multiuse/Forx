# Windows x86-64 backend status

**Not supported yet.** This directory is reserved for the native Windows x86-64 compiler backend and runtime.

The current implementation is Linux-specific: it emits ELF/System V x86-64 assembly, relies on POSIX process and filesystem APIs, and links Linux runtime archives. A Windows port needs a PE/COFF code-generation and linking path, Windows process/path handling, and a native runtime implementation.

Until those components and Windows CI tests exist, the installers must report that Windows is unsupported instead of copying Linux binaries.
