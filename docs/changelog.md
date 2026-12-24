# Changelog

## 1.2.01

- Specialize `compare` dispatch for scalar constants and string literals while preserving source-order matching and the `noone` fallback.
- Emit direct conditional branches for boolean comparison results instead of materializing temporary boolean values.
- Reduce stack traffic for integer arithmetic with constants and local `+=` / `-=` assignments.
- Add reproducible A/B benchmarks for Fibonacci, integer loops, the sieve, and multi-arm `compare`.
- Run baseline-versus-candidate benchmark comparisons in pull-request CI and upload the JSON measurements.

## 1.2.00

- Add `break` and `continue` for `while` and `for` loops.
- Add `compare` with ordered typed cases and a unique `noone` fallback.
- Add `try` / `catch error as name` for runtime traps, including error propagation across Forx calls.
- Support combining `try` with a `with` struct-access block.
- Execute deferred cleanup registered in a protected block when a runtime trap is caught.
- Add regression coverage for successful control flow, caught arithmetic errors, and invalid loop transfers.

## 1.0.01

- Replace the misleading `@bytesreservados` intrinsic with explicit `@N` byte reservations.
- Define `var name type` as the only supported declaration order.
- Allocate the requested per-variable storage in the stack frame with 8-byte slot alignment.
- Keep the typed variable's normal zero/default initialization; `@N` is not a value expression.
- Reject reservations smaller than 8 bytes, non-integer values, and reservations above 1 MiB.
- Add regression coverage for 12-byte stack layout, too-small reservations, the removed intrinsic,
  and the reversed `var type name` declaration order.
- Update release documentation, CLI version, installer metadata, and examples.


## 1.3.00 (development)

- Add `when promise { ... }` as a non-blocking, single-use Promise continuation with GC-managed captures and shutdown draining.
- Allow continuation blocks to shadow the Promise name with its resolved result value.
- Fix nested struct-method receiver resolution for chains such as `self.child.add()`.
- Track Promise consumption across mutually exclusive `if/else` branches and reject unsafe repeated consumption from loops.
- Simplify `with` block parsing and cover its receiver lifetime when captured by `when`.
- Add cross-platform regressions for deferred and immediate continuations, captured `self`, nested methods, and Promise flow.

- Introduce the builtin `time` namespace on Linux x86-64 and Windows x86-64.
- Add millisecond-based blocking `sleep`, `delay`, and `sleepMs` entry points.
- Add builtin `string` utilities for byte length, substring, search, trimming, case conversion, and literal replacement.
- Add builtin `string.regex` matching, search, and global replacement with a bounded, documented regex subset.
- Add native `async func` declarations, typed `T:promisse` handles, and the `await` expression on Linux and Windows.
- Schedule async functions and async struct methods on the bounded worker pool, support nested awaits, and release unawaited tasks at scope exit.
- Add implicit struct-method receivers through `self`, transparent `type Name = ExistingType;` aliases, and scalar `float64` async arguments/results.
- Root completed asynchronous results in the garbage collector; make worker allocations collectible again when the task pool becomes idle.
- Support namespace aliases and selective imports for both string modules.
- Add inline transformation masks and reusable mask types; masks bind `self` to an input value evaluated once.
- Allow masks to transform values produced by `await`, with promise handles still consumed linearly.
- Add the builtin `str` module with byte-oriented `splitAllChars` and newline-oriented `split` operations.
- Add Linux and Windows regression coverage for time, string, regex, async/await, and compile-time errors.
- Promise chaining, cancellation, async I/O, transformation masks, and advanced regex constructs remain unsupported.
