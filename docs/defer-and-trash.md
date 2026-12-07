# defer and trash

## trash

`trash` is a statement that discards a value:

```forx
trash value;          // clears a variable
trash point.x;        // clears a field
trash 12345;          // discards any expression
```

- For a variable, field, or element, the slot is set to zero and the referenced object becomes collectable.
- For a `File`, the file is closed.
- For a `ContRun` (container handle), it is released.
- `trash` of a `void` expression is a compile error.

## defer

`defer` schedules a direct call to a Forx function that returns `void`. The call runs when the current function returns, in last-in, first-out order. Arguments are evaluated when the `defer` statement runs:

```forx
import "std";

func closeSafely() {
    std.println("cleanup complete");
}

func report(value int) {
    std.println(value);
}

func runTask() {
    var snapshot int = 7;
    defer report(snapshot);     // evaluates snapshot now (7)
    defer closeSafely();        // runs first on return
    snapshot = 99;
    std.println("working");
    return;
}

runTask();
```

Output:

```text
working
cleanup complete
7
```

Limits: the target must be a named function that returns `void`, not an extern, and `defer` accepts at most six arguments.
