# Known limitations (Forx 1.3.00)

- **Platform.** Native compiler/runtime targets are Linux x86-64 and Windows x86-64. Other operating systems and architectures are unsupported.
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

Native `async func`, typed `T:promisse`, `await`, and non-blocking `when`
continuations use the four-worker task pool. Promise handles are single-use;
they are consumed by either `await` or `when`. Unawaited handles are joined
and released when their containing scope exits. `await` blocks the current
thread; `when` registers a callback and lets the regular flow continue.
Callbacks can outlive the function that registered them, and registered
callbacks are drained before process shutdown. Scalar captures are snapshots;
managed references to strings, arrays, and structs retain the same object.
Concurrent mutation of captured mutable objects is the programmer's
responsibility. Async scalar `float64` parameters and return values are
supported. Async file/network I/O and non-blocking `time.sleepAsync` are not
implemented. Promise handles cannot be copied, aliased, passed as arguments,
stored in structs, or boxed into `any`. Runtime traps that escape an async
function are not converted into a promise error value; handle expected
failures inside the async function.

Worker allocations are protected while at least one task is queued or running.
When the pool becomes idle, those objects become eligible for ordinary GC
tracing; completed task results remain rooted until their promise handles are
released. This avoids permanently pinning allocations made on worker threads.

Struct methods with implicit `self` and transparent derived type aliases are
supported. Transformation masks use a compile-time expression template:

- Inline form: `var value OutputType:transform(self) = input;`
- Reusable form: `var MaskName vartype = OutputType:transform(self);`
- A mask evaluates its input once, binds it to `self`, then evaluates the
  transformation expression and stores the resulting value.
- A reusable mask is compile-time metadata and can only be declared at module
  scope. It cannot be combined with additional pointer or array modifiers.
- Apply a mask to an asynchronous result by awaiting the promise in the
  initializer, for example `var lines string[]:str.split(self) = await content;`
- Promise handles cannot be passed directly to masks. Await the handle first;
  this consumes the single-use promise in the same way as any other `await`.
- The builtin `str.splitAllChars` splits UTF-8 strings by byte, not Unicode
  code point. `str.split` splits on LF, preserves empty lines, and strips a
  CR directly before LF for CRLF input.
- `:promise` and the existing `:promisse` spelling both declare
  `Future<T>` values.

Masks are expression transformations, not bitwise operations. They are
statically type-checked at each use; the expression must produce the output
type declared by the mask.
