# Memory model

Forx manages memory automatically. You do not allocate or free memory with library calls: arrays, structs, `any` boxes, string concatenation, and array growth are managed by the runtime and reclaimed by the garbage collector (see [garbage-collector.md](garbage-collector.md)).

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

## Empty variables and @bytesreservados

Declaring a variable without a value reserves storage for it. Every scalar, pointer, string, and array variable takes one 8-byte slot. A struct stored by value takes one slot per field.

`@bytesreservados` tells you how many bytes the latest empty variable occupies. It can only initialize a variable declaration, and it refers to the most recent empty variable declared before it:

```forx
import "std";

struct Point {
    x int;
    y int;
}

var point Point;                        // empty: reserves 16 bytes
var pointBytes int = @bytesreservados;  // 16

var count int;                          // empty: reserves 8 bytes
var countBytes int = @bytesreservados;  // 8

std.println(pointBytes);
std.println(countBytes);
```

The value has type `int`, so the target variable must be declared `int`. If no empty variable precedes it, the compiler reports `E030`.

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
