# Changelog

## 1.0.01

- Replace the misleading `@bytesreservados` intrinsic with explicit `@N` byte reservations.
- Define `var name type` as the only supported declaration order.
- Allocate the requested per-variable storage in the stack frame with 8-byte slot alignment.
- Keep the typed variable's normal zero/default initialization; `@N` is not a value expression.
- Reject reservations smaller than 8 bytes, non-integer values, and reservations above 1 MiB.
- Add regression coverage for 12-byte stack layout, too-small reservations, the removed intrinsic,
  and the reversed `var type name` declaration order.
- Update release documentation, CLI version, installer metadata, and examples.
