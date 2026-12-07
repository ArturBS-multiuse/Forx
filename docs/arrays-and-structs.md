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
