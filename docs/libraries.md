# Libraries

Forx has a small builtin core and a set of libraries that are installed on demand. Builtin modules are always available with `import`; library modules must be installed with `frx` first.

| Module | Kind | What it provides | Reference |
|---|---|---|---|
| `std` | builtin | Printing and console input | [module-system.md](module-system.md) |
| `array` | builtin | Dynamic integer arrays | [arrays-and-structs.md](arrays-and-structs.md) |
| `fs` | builtin | File reading and writing | [module-system.md](module-system.md) |
| `container` | builtin | Worker-pool containers | [module-system.md](module-system.md) |
| `net`, `net/http` | builtin | TCP/UDP sockets and a minimal HTTP/1.1 server | [net.md](net.md) |
| `net/tls`, `net/websocket` | builtin | TLS and WebSocket helpers | [module-system.md](module-system.md) |
| `math` | library | Integer and floating-point math | [libraries/math.md](libraries/math.md) |
| `os` | library | Environment, time, processes, and paths | [libraries/os.md](libraries/os.md) |
| `curl` | library | HTTP and HTTPS client over libcurl | [libraries/curl.md](libraries/curl.md) |

## Installing library modules

```bash
cd my-app
frx install math os curl    # automatically fetch from ForxLibs, then copy into fxm/
frx run
```

`frx install` reads `moma` to know which modules the project depends on. When a required
module is missing locally, Forx downloads or updates the official
[ForxLibs repository](https://github.com/ArturBS-multiuse/ForxLibs) automatically. Running
`frx libs sync` manually is optional and can be used to prefetch or update the repository.

The manifest format is:

```json
{
  "manifestVersion": 1,
  "name": "my-app",
  "version": "0.1.0",
  "dependencies": { "math": {}, "os": {}, "curl": {} }
}
```

Each library is a directory with `main.fx` (the Forx interface), `native.c` (the C implementation), and `module.json` (build metadata). Library calls are qualified with the module name, for example `math.sqrt(2.0)`.

## Requirements

- `math` and `os` need a C compiler (`cc`) and the standard C library.
- `curl` needs the libcurl runtime and its development link (`libcurl.so`), usually provided by `libcurl4-openssl-dev` on Debian and Ubuntu or `libcurl-devel` on Fedora. No curl headers are needed to build.
- `frx doctor` checks these tools and the module library.
