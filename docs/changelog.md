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

- Introduce the builtin `time` namespace on Linux x86-64 and Windows x86-64.
- Add millisecond-based blocking `sleep`, `delay`, and `sleepMs` entry points.
- Add builtin `string` utilities for byte length, substring, search, trimming, case conversion, and literal replacement.
- Add builtin `string.regex` matching, search, and global replacement with a bounded, documented regex subset.
- Support namespace aliases and selective imports for both string modules.
- Add Linux and Windows regression coverage, including missing-import negative tests.
- Async/await, Promise/Future, masks, contextual `self`, regex captures/groups/alternation, and non-blocking sleep remain planned work.
