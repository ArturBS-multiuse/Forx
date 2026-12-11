# Platform support

## Supported targets

| Target | Compiler | Runtime | Installer |
| --- | --- | --- | --- |
| Linux x86-64 | Supported | Supported | Supported |
| Windows x86-64 | Not implemented | Not implemented | Reports unsupported |
| Other operating systems / architectures | Not implemented | Not implemented | Reports unsupported |

The installer never copies a binary built for a different operating system. Unsupported systems receive a clear `No support, sorry` message and a non-zero exit status.

## Repository layout

```text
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
│       └── README.md
├── installers/
│   ├── linux_x86_64/
│   │   ├── install.sh
│   │   └── uninstall.sh
│   └── windows_x86_64/
│       ├── install.ps1
│       └── uninstall.ps1
└── src/
    ├── linux_x86_64/
    └── windows_x86_64/
```

The root scripts detect the operating system and architecture, then delegate to the matching platform installer. The Windows scripts currently stop without changing files because no native Windows compiler or runtime is shipped.

## Running the compiler without installation

On a supported Linux x86-64 machine, the compiler is a regular native executable:

```bash
./bin/linux_x86_64/forx --version
./bin/linux_x86_64/forx run examples/hello.fx
```

The runtime archives must remain beside the compiler so the compiler can locate them when it links generated programs.

## What a Windows port requires

Windows support is more than a packaging change. The current implementation emits Linux ELF/System V x86-64 assembly, invokes Linux toolchain conventions, and uses POSIX process and runtime APIs. A native Windows target needs a PE/COFF code-generation and linking path, Windows process/path handling, and Windows implementations of the runtime APIs, followed by native Windows CI coverage.
