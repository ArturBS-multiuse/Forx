# Platform support

## Supported targets

| Target | Compiler | Runtime | Installer |
| --- | --- | --- | --- |
| Linux x86-64 | Supported | Supported | Supported |
| Windows x86-64 | Supported | Supported | Supported |
| Other operating systems / architectures | Not implemented | Not implemented | Reports unsupported |

Forx ships separate native compiler and runtime builds for Linux x86-64 and Windows x86-64. The platform installers never copy a binary built for a different operating system.

## Windows x86-64

The Windows compiler emits PE/COFF executables using MinGW-w64 UCRT64. The target includes the native garbage collector, filesystem, containers, and WinSock/OpenSSL networking runtime. The released compiler and generated Forx programs are linked statically against MinGW/OpenSSL libraries where possible, so users do not need MSYS2 or MinGW installed to run the released tools. Windows UCRT and standard Win32 system libraries remain operating-system dependencies.

Install from a Forx checkout containing the generated Windows release binaries:

    .\install.ps1
    forx --version

The default per-user install directory is %LOCALAPPDATA%\Programs\Forx. The installer adds this directory to the user's PATH. To choose another directory:

    .\install.ps1 -InstallPath "D:\Tools\Forx"

Uninstall Forx while preserving user projects and library/configuration data:

    .\uninstall.ps1

The Windows build uses MinGW-w64 UCRT64 GCC/G++, binutils, WinPthreads, and OpenSSL development libraries. The GitHub Actions Windows workflow validates the PE/COFF compiler, runtime archives, import syntax, source-level extern binding, and native executable output.

## Linux x86-64

The Linux compiler is a native ELF executable:

    ./bin/linux_x86_64/forx --version
    ./bin/linux_x86_64/forx run examples/hello.fx

Install and uninstall using:

    ./install.sh
    ./uninstall.sh

The runtime archives must remain beside the compiler so it can locate them when linking generated programs.

## Repository layout

    /
    ├── install.sh
    ├── uninstall.sh
    ├── install.ps1
    ├── uninstall.ps1
    ├── bin/
    │   ├── linux_x86_64/
    │   │   ├── forx
    │   │   └── libforx_*_runtime.a
    │   └── windows_x86_64/
    │       ├── forx.exe
    │       └── libforx_*_runtime.a
    ├── installers/
    │   ├── linux_x86_64/
    │   └── windows_x86_64/
    └── src/
        ├── linux_x86_64/
        └── windows_x86_64/

## Unsupported platforms

macOS, 32-bit Windows, ARM64 Windows, and other operating systems or architectures are not currently supported. The generic installer detects the target and exits with a non-zero status instead of installing a mismatched binary.
