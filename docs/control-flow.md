# Control flow, comparison, and runtime errors

Forx 1.2.01 supports loop transfers, optimized multi-branch comparison, and runtime error handlers.

## break and continue

Use `break` to leave the nearest `while` or `for` loop. Use `continue` to skip the rest of the current iteration. In a `for` loop, `continue` runs the step clause before checking the condition again.

```forx
import "std";

var i int = 0;
while i < 10 {
    i++;
    if i == 7 {
        break;
    }
    if i == 4 {
        continue;
    }
    std.println(i);
}
```

Both statements require an enclosing loop. They cannot be used at top level or inside a function that is not itself inside a loop.

## compare

`compare expression { ... }` evaluates its subject once and checks the cases in order. Each ordinary case must have the same type as the subject. The first matching case runs, then control continues after the `compare`; cases do not fall through.

`noone` is an optional fallback label. It runs only when none of the ordinary cases match, and can appear at most once. It is special to `compare`, not a general expression or type.

Integer, boolean, error-code, and nullable scalar cases with constant values are lowered to direct compare-and-branch instructions. String literal cases use direct string comparison. The compiler keeps cases in their original order, evaluates the subject once, and retains a generic path for non-constant case expressions.

```forx
import "std";

var state string = "good";
compare state {
    "good" -> {
        std.println("Everything is fine");
    };
    "bad" -> {
        std.println("Something failed");
    };
    "normal" -> {
        std.println("Nothing unusual");
    };
    noone -> {
        std.println("Unknown state");
    };
}
```

## try and catch

`try` handles runtime traps raised while its body executes. The catch clause receives the runtime code as an `error` value:

```forx
import "std";

var result int = 0;
try {
    result = 10 / 0;
} catch error as e {
    if e == E045 {
        std.println("Division by zero");
    }
}
```

The current runtime errors that can be caught are:

- `E042`: array index out of bounds.
- `E043`: null reference or dereference.
- `E044`: allocation failure or invalid allocation size.
- `E045`: integer overflow or division by zero.
- `E046`: negative argument to `sleepMs`.

Errors raised in a called Forx function propagate to the active handler. Defers registered after entering the `try` are executed while unwinding to its `catch`. Compile-time errors (such as syntax and type errors) cannot be caught. A function returning an `error` value does not throw automatically; it must still be checked by the caller.

## Combining try with

Use `try with receiver as alias { ... } catch error as e { ... }` when a struct context should only be active inside the protected block:

```forx
struct Player {
    health int;
}

var player Player;
player.health = 100;

try with player as p {
    p.health = p.health / 0;
} catch error as e {
    if e == E045 {
        // The failed assignment did not update player.health.
    }
}
```

The receiver is evaluated once. The alias provides explicit field access with `p.field`; the protected scope and the `with` scope end before execution continues after the statement.
