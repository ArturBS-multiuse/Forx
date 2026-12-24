# Arrays and structs

## Arrays

```forx
import "std";
import "array";

var values int[] = array.newInt(2);
values[0] = 20;
values[1] = 22;
values = array.append(values, values[0] + values[1]);

std.println(values[2]);             // 42
std.println(array.len(values));     // 3
trash values;
```

- `array.newInt(n)` creates a zero-filled integer array of length `n`.
- `array.append(a, v)` returns a new array with `v` added. Assign the result back.
- `array.len(a)` returns the length.
- Indexing is bounds-checked. An out-of-range index stops the program with runtime code `E042`.
- Multidimensional integer arrays are supported.

## Structs

```forx
import "std";

struct Point {
    x int;
    y int;
}

var point Point;
point.x = 19;
point.y = 23;
std.println(point.x + point.y);     // 42
trash point;
```

A typed variable can request additional stack-frame storage with `var name type = @N`. The requested reservation is at least 8 bytes and is aligned by the compiler; struct payloads continue to use the managed runtime representation. Nested structs and struct fields that hold managed references are kept alive by the collector through the object that contains them.

## With blocks

A `with` block opens a struct context and exposes that struct's fields as unqualified
names for the duration of the block:

```forx
with square {
    var half int = x / 2;
    x = x + 1;
}
```

The expression is evaluated once when entering the block. A struct value or a pointer to a
struct can be used.

Nested unaliased contexts are allowed only when their promoted field names do not overlap.
For example, nesting two structs that both contain `x` is a compile-time error. Use `as`
to keep the nested struct explicitly named instead:

```forx
with square {
    with pointer as p {
        var difference int = x - p.x;
    }
}
```

An aliased context does not promote its fields; access them through the alias (such as
`p.x`). This avoids ambiguous field names while keeping the outer context's fields available.
The receiver expression is evaluated once on entry, and its managed reference remains
available for the whole block. A `with` context can be captured by a `when` continuation;
the callback retains the receiver object even after the original function has returned.

## Struct methods and self

A struct can declare methods alongside its fields. Each method receives the instance
as an implicit first parameter named `self`:

```forx
struct Point {
    x int;
    y int;

    func translate(dx int, dy int) void {
        self.x += dx;
        self.y += dy;
    }
}

var point Point;
point.translate(3, 4);
```

Methods can be asynchronous as well. Their implicit receiver counts toward the
six-parameter native calling limit. Chained calls on nested struct fields are supported,
for example `self.child.add(1)`; each method receives the final receiver through its
own implicit `self`.

## Derived type aliases

Use `type Name = ExistingType;` to create a transparent alias for an existing type.
Aliases can refer to scalar types, arrays, structs, or promise types:

```forx
type UserId = int;
type Labels = string[];
type TaskResult = int:promisse;

var id UserId = 42;
```

Aliases are resolved by the compiler and do not introduce a distinct nominal runtime
representation. The earlier `var Name vartype = ExistingType;` declaration remains
supported for compatibility.
