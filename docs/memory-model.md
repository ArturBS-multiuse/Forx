# Memory model

Forx manages memory automatically. You do not allocate or free memory with library calls: arrays, structs, `any` boxes, string concatenation, promise results, and array growth are managed by the runtime and reclaimed by the garbage collector (see [garbage-collector.md](garbage-collector.md)).

## Automatic by default

```forx
import "std";
import "array";

var values int[] = array.newInt(1024);
values[0] = 42;
std.println(values[0]);
```

When `values` goes out of scope, it is unreachable and the collector reclaims it later.

## Releasing early with trash

`trash` drops a reference now instead of at scope exit:

```forx
trash values;
```

For a `File` or a container handle, `trash` also closes or releases the resource immediately. For other values, the memory is reclaimed by the next collection.

## Explicit byte reservation

Use `@N` in a variable initializer to reserve N bytes of stack-frame storage for that variable.
It is a reservation directive, not an integer value assignment. The variable is initialized to
its normal zero/default value.

The declaration order is strictly `var name type`:

```forx
import "std";

var num int = @12;       // reserves 12 bytes for num; num starts at 0
var next int = 42;
std.println(num);        // 0
std.println(next);       // 42
```

The byte count must be an integer literal from 8 through 1,048,576. Stack slots remain
8-byte aligned and the complete frame is rounded up to a 16-byte boundary, so alignment
padding may increase the total frame size. The old `@bytesreservados` form is no longer
supported.

`var num int` is valid. `var int num` is invalid; the name always precedes the type.
Use `@N` only on a variable declaration initializer. It is not a general expression and
does not assign the number N to the variable.

## Pointers

A parameter declared as `*int` accepts an assignable integer lvalue directly, so the caller does not write `&` at the call site:

```forx
func increment(value *int) {
    &value += 1;
}

var number int = 41;
increment(number);   // number is now 42
```

Inside that one-level pointer parameter, `&parameter` and `*parameter` both refer to the value. Pointer arithmetic is not supported.

## Removed in 0.1.00

The builtin `memory.*` operations (`alloc`, `allocZeroed`, `realloc`, `free`, `release`, `zero`, `copy`) and the `gc.collect`, `gc.bytes`, and `gc.objects` functions were removed. Programs that used them should drop the calls and rely on automatic collection and `trash`.
