# Known limitations (Forx 1.3.00)

- **Platform.** The prebuilt release targets Linux x86-64 only.
- **Native code needs frx.** `forx run` and `forx build` on a file that imports a library do not compile the library's C sources. Use `frx run` or `frx build`.
- **Garbage collection.** The collector is conservative and automatic. `trash` is the only manual release. A programmer-tunable "semi-automatic" mode is not implemented.
- **Pointers.** Pointer safety is not verified; invalid use can corrupt memory.
- **Static linking.** `--static` cannot be used with programs that import `net`, `net/http`, or `net/tls`.
- **OpenSSL development libraries.** Importing `net` (any `net/*` module) links `-lssl` and `-lcrypto`, so `libssl-dev` must be installed to build such programs.
- **curl needs libcurl.** The runtime and development link (`libcurl.so`) must be installed. `curl` state (status, last error) is process-wide.
- **Modules need git.** The default Modules Location is a git clone of ForxLibs; offline machines need a local checkout.
- **Diagnostics are compact.** Messages are hidden unless `FORX_VERBOSE=1`.
- **Performance.** The code generator is simple; see [benchmark.md](benchmark.md).
- **Legacy extension.** `.fg` source files are still accepted.


## Forx 1.3.00 development status

The builtin `time` namespace currently provides blocking millisecond delays through
`time.sleep(milliseconds)`, `time.delay(milliseconds)`, and
`time.sleepMs(milliseconds)`. These calls require `import time`.

The `string` and `string.regex` builtins are available on both targets. String
lengths and slices use UTF-8 byte offsets; case conversion is ASCII-only. The regex
engine supports literals, dot, bracket classes/ranges, common escaped character
classes, anchors, and greedy `*`, `+`, and `?` quantifiers. Groups, alternation,
counted quantifiers, captures, lookarounds, backreferences, flags, and Unicode
character properties are not implemented. Patterns longer than 4,096 bytes are rejected, and matching has a fixed step budget.

Native `async func`, typed `Future<T>`, and `await` are implemented using the
existing four-worker task pool. A Future is single-use; unawaited Futures are
joined and released when their containing scope exits. `await` blocks the
current thread until the result is ready. Promise chaining, cancellation,
async I/O, and non-blocking `time.sleepAsync` are not implemented. Async
functions require explicit return types and currently reject scalar
`float64` parameters and return values. Future values cannot be copied,
aliased, passed as arguments, stored in structs, or boxed into `any`.
Runtime traps that escape an async function are not converted into a
Future error value; handle expected failures inside the async function.
The conservative collector does not scan worker stacks, so allocations made
by async/container workers are pinned until process shutdown. Allocation-heavy
long-running tasks can therefore increase retained memory.

Context-sensitive `self` and transformation masks remain planned work.
