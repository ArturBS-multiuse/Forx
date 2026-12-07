# Forx 0.1.00

Forx is a small, statically compiled language for Linux x86-64. It has a builtin core for printing, arrays, files, and networking, automatic memory management, and a library system that adds `math`, `os`, and `curl` on demand.

## Created by

This first release (version 0.1.00) was created collaboratively by free language models:

- **Grok** — Documentation manager
- **ChatGPT** — Programmer and tester
- **Claude** — Programmer

The current version took approximately **336 hours** of development effort to complete.

## How Forx works

Forx is a **statically compiled** language that produces native x86-64 Linux executables. The pipeline is:

1. The `forx` compiler parses `.fx` (or legacy `.fg` / `.frx`) source files.
2. It type-checks the program and generates straightforward stack-based x86-64 assembly (no advanced register allocator or optimizer yet).
3. The assembler (`as`) and linker produce a native binary that links against the Forx runtime libraries (GC, arrays, file system, networking, containers).
4. Memory is managed by a **conservative mark-and-sweep garbage collector**. You do not call `malloc`/`free`. Arrays, strings, structs, and other managed objects are reclaimed automatically when they become unreachable. The `trash` statement drops a reference immediately; `defer` schedules cleanup at the end of a function.
5. Builtin modules (`std`, `array`, `fs`, `container`, `net`, `net/http`, …) are always available. Optional libraries (`math`, `os`, and `curl`) are installed on demand via the `frx` tool from the ForxLibs repository. Libraries are implemented as a thin Forx interface (`main.fx` with `extern` declarations) plus a C implementation that is compiled and linked when you build the project.

The project manager `frx` handles initialization, dependency installation, library sync, and environment checks (`frx doctor`).

## Current advantages

- **Native performance**: Compiles to real machine code. On the micro-benchmarks below it is many times faster than Python and competitive with JavaScript/Node.js, though still slower than optimized C, Go, and Rust.
- **Simple memory model**: Automatic garbage collection + optional early release with `trash`. No manual `free` for ordinary data.
- **Small, focused language**: Easy to learn. Clear separation between builtin core and installable libraries.
- **Practical standard library pieces**: File I/O, dynamic arrays, basic networking (sockets + minimal HTTP server), and optional math/os/curl modules.
- **Fast iteration**: `forx run` / `frx run` compile and execute quickly for small programs.
- **Open source**: MIT licensed.

## Current disadvantages / limitations

- **Linux x86-64 only** (prebuilt release).
- **Simple code generator**: No aggressive optimizations or register allocation, so pure numeric code is several times slower than gcc -O2 / Go / Rust (geometric mean ~4.88× C on the latest benchmarks).
- **Conservative GC**: Can keep objects alive longer than necessary; does not move objects; pointer safety is not statically verified.
- **Limited platform and toolchain support**: Needs a C compiler, assembler, and (for some features) OpenSSL / libcurl development packages.
- **Library modules require `frx`**: Direct `forx run` on a file that imports a library does not build the library’s C code.
- **Diagnostics are terse** by default (set `FORX_VERBOSE=1` for full messages).
- **Early stage**: Missing many features expected in a mature language (generics, richer standard library, cross-compilation, Windows/macOS support, advanced concurrency primitives, etc.).

See [docs/known-limitations.md](docs/known-limitations.md) for the full list.

## Benchmark results

Latest measured results (median of runs, same three workloads: recursive `fib(32)`, tight integer loop of 30 000 000 iterations, and Sieve of Eratosthenes up to 5 000 000). Geometric mean relative to C:

| Language     | fib      | loop      | sieve     | vs C (geometric mean) |
|--------------|----------|-----------|-----------|-----------------------|
| Python       | 696.0 ms | 8474.4 ms | 2790.6 ms | 59.10x                |
| C            | 12.5 ms  | 92.1 ms   | 69.0 ms   | 1.00x                 |
| **Forx**     | 110.2 ms | 293.5 ms  | 287.0 ms  | **4.88x**             |
| Go           | 27.2 ms  | 96.6 ms   | 63.8 ms   | 1.28x                 |
| Rust         | 15.4 ms  | 70.0 ms   | 59.8 ms   | 0.93x                 |
| JavaScript   | 116.4 ms | 669.0 ms  | 148.0 ms  | 5.25x                 |

Forx is native code, so it is far faster than Python and slightly faster than JavaScript on the geometric mean. It is still roughly 5× slower than C and noticeably slower than Go and Rust on these micro-benchmarks. The compiler currently emits straightforward stack-based x86-64 code without a register-allocating optimizer, and each managed array access is bounds-checked.

Full details and reproduction instructions are in the separate `Forx-benchmark-0.1.00` package and in [docs/benchmark.md](docs/benchmark.md).

## Possible future commercial uses

Even in its current early form, Forx could be interesting for several commercial scenarios once it matures:

- **Embedded / IoT edge services** on Linux devices — small binary, native speed, automatic memory management.
- **Internal tools and scripting replacement** where a company wants something faster and more structured than shell or Python for performance-critical automation, while keeping a simple syntax.
- **Backend microservices** that need solid networking and file handling without the runtime overhead of a heavy managed language.
- **Teaching / research platform** — a clean, small compiler and runtime that can be studied or extended.
- **Specialized domain languages** — companies could fork or extend Forx for niche domains (finance, data pipelines, network appliances) where native speed and controlled memory behavior matter.
- **Lightweight alternative** to larger languages for constrained Linux environments (containers, appliances, single-board computers).

Future commercial versions could add an optimizer, better GC (or optional manual control), multi-platform support, a richer standard library, and tooling (package registry, IDE integration, static analysis) that would make the above use cases more practical.

## What's new in 0.1.00

Breaking changes from 1.0.2:

- `import "console"` is now `import "std"`, and calls use `std.`.
- The `gc` namespace (`gc.collect`, `gc.bytes`, `gc.objects`) and the `memory` module were removed. Memory is collected automatically; `trash` releases a reference early.
- `math` is no longer builtin. Install it with `frx install math`.
- `os` and `curl` are new library modules.
- `@bytesreservados` reports the bytes reserved by the latest empty variable.
- Native (`extern`) functions accept and return `float64`.
- Diagnostics show a code per line; set `FORX_VERBOSE=1` for messages.

## Install

Prebuilt release, Linux x86-64:

```bash
tar -xzf Forx-0.1.00.tar.gz && cd Forx-0.1.00
./install.sh            # installs dependencies, then Forx
frx doctor
```

To use library modules, fetch the ForxLibs repository:

```bash
frx libs sync
```

`curl` also needs the libcurl development link (`libcurl4-openssl-dev` on Debian/Ubuntu, `libcurl-devel` on Fedora).

## Quick start

```bash
frx init hello && cd hello
```

`main.fx`:

```forx
import "std";
import "math";

std.println("Hello from Forx!");
std.println(math.sqrt(81.0));
```

Add the library to `moma`, then:

```bash
frx install
frx run
```

## Language at a glance

```forx
import "std";

struct Point {
    x int;
    y int;
}

func distanceSquared(a Point, b Point) int {
    var dx int = a.x - b.x;
    var dy int = a.y - b.y;
    return dx * dx + dy * dy;
}

var origin Point;
var target Point;
target.x = 3;
target.y = 4;
std.println(distanceSquared(origin, target));   // 25
trash target;
```

- Types: `int`, `float64`, `bool`, `string`, `error`, arrays (`int[]`), structs, pointers (`*int`).
- Declarations: `var name type = value;`. Empty declarations reserve storage.
- Control flow: `if` / `else if` / `else`, `while`, `for i = 0; i < n; i++`.
- Cleanup: `defer` for end-of-function calls, `trash` to release a value now.

## Memory

Memory is automatic. Arrays, structs, and strings are reclaimed when unreachable. `trash` releases a reference immediately, and `@bytesreservados` reports the size of the latest empty variable:

```forx
var point Point;                        // empty: reserves 16 bytes for two int fields
var size int = @bytesreservados;        // 16
```

See [docs/memory-model.md](docs/memory-model.md) and [docs/garbage-collector.md](docs/garbage-collector.md).

## Modules and libraries

| Kind     | Modules |
|----------|---------|
| Builtin  | `std`, `array`, `fs`, `container`, `net`, `net/http` (also `net/tls`, `net/websocket`) |
| Library  | `math`, `os`, `curl` (installed from ForxLibs) |

Library reference: [docs/libraries.md](docs/libraries.md), with one page per library: [math](docs/libraries/math.md), [os](docs/libraries/os.md), [curl](docs/libraries/curl.md).

## Tools

- `forx`: compile, run, and check programs. See [docs/cli.md](docs/cli.md).
- `frx`: create projects, install libraries, check the environment (`frx doctor`).

## Examples

The `examples/` folder covers each feature with commented programs:

| Program | Shows |
|---------|-------|
| `hello.fx`, `basics.fx`, `strings.fx`, `floats.fx` | Output, types, strings, floats |
| `control.fx`, `functions.fx` | Loops, conditionals, functions, recursion |
| `arrays.fx`, `structs.fx`, `pointers.fx` | Collections, records, pointer parameters |
| `defer-trash.fx`, `garbage-collection.fx`, `reserved-bytes.fx` | Cleanup and memory |
| `libraries/math.fx`, `libraries/os.fx`, `libraries/curl.fx` | Library modules (need `frx install`) |

Run one with `forx run examples/control.fx`.

## Tests

```bash
LIBS=/path/to/ForxLibs ./tests/run.sh
```

Runs the builtin examples, the library examples (through `frx install`), and negative cases that must fail to compile. Without `LIBS`, the library examples are skipped.

## Documentation

- [CLI](docs/cli.md)
- [Module system and extern functions](docs/module-system.md)
- [Libraries](docs/libraries.md)
- [Memory model](docs/memory-model.md) · [Garbage collector](docs/garbage-collector.md) · [defer and trash](docs/defer-and-trash.md)
- [Networking: net and net/http](docs/net.md)
- [Arrays and structs](docs/arrays-and-structs.md)
- [Error table](docs/error-table.md)
- [Known limitations](docs/known-limitations.md)
- [Benchmark](docs/benchmark.md)

## Migrating from 1.0.2

| 1.0.2 | 0.1.00 |
|-------|--------|
| `import "console";` / `console.println(x)` | `import "std";` / `std.println(x)` |
| `import "memory";` / `memory.alloc(...)` | Remove. Memory is automatic; use `trash` to release early. |
| `gc.collect()`, `gc.bytes()` | Remove. |
| `import "math";` (builtin) | `frx install math`, then `import "math";` (same names; `abs`, `min`, `max`, `clamp` are int, `absf`, `minf`, `maxf`, `clampf` are float). |

## License

MIT. See [LICENSE](LICENSE).
