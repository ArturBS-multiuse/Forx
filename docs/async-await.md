# Async Functions and Promises

Forx supports native asynchronous functions on Linux x86-64 and Windows x86-64. Async
functions run on the bounded native worker pool and return a typed promise handle.

## Declaring an async function

Use `async func` followed by an explicit result type:

```forx
import time;

async func calculate(left int, right int) int {
    time.sleep(10);
    return left + right;
}
```

Calling an async function schedules its work immediately and returns a promise. The
canonical type syntax puts the result type first:

```forx
import std;

var first int:promisse = calculate(20, 22);
var second int:promisse = calculate(1, 41);

// Both tasks have been scheduled before either result is awaited.
std.println(await first);
std.println(await second);
```

`T:promisse` means a promise that eventually produces a value of type `T`.
`void:promisse` represents a task with no result. The older `Future<T>` spelling is
still accepted for source compatibility, but new code should use `T:promisse`.

Scalar `float64` arguments and return values use the same bit-preserving internal
calling convention as ordinary Forx functions.

## Awaiting a result

`await` accepts a promise and evaluates to its result type:

```forx
async func fetchLabel() string {
    return "ready";
}

var label string:promisse = fetchLabel();
std.println(await label);
```

Awaiting currently blocks the calling thread until the task completes. It does not
suspend and resume the current function on an event loop. Other queued tasks continue
running concurrently.

An async function can await another async function:

```forx
async func inner() int {
    return 42;
}

async func outer() int {
    var result int:promisse = inner();
    return await result;
}

std.println(await outer());
```

Worker threads cooperatively execute queued work while waiting for nested tasks, so
workers do not deadlock solely because they are all awaiting child tasks.

## Struct methods and self

Structs may define regular or async methods. The compiler supplies the receiver as the
first parameter, named `self`:

```forx
struct Counter {
    value int;

    func add(delta int) int {
        self.value += delta;
        return self.value;
    }

    async func addLater(delta int) int {
        self.value += delta;
        return self.value;
    }
}

var counter Counter;
counter.value = 10;
std.println(counter.add(5));

var pending int:promisse = counter.addLater(7);
std.println(await pending);
```

The receiver is evaluated once and retained as a normal argument for the duration of
the call. Async methods use the same ownership rules as async functions.

## Promise ownership and cleanup

Promise handles are single-use task handles:
- Initialize a promise variable directly from an async function call.
- Await it at most once.
- Do not copy or alias it, pass it as an argument, store it in a struct, or box it into
  `any`.
- Do not discard an async call result as a standalone expression.

An unawaited promise is joined and released automatically when its containing scope
exits. The task result is registered as a GC root until its handle is consumed or
cleaned up, keeping managed results such as strings alive.

## Runtime and remaining limits

- Async work uses a bounded four-worker pool. Functions support up to six total
  parameters, including the implicit `self` parameter for methods.
- Await is blocking. There is no event-loop coroutine suspension, promise chaining,
  cancellation API, async file/network I/O, or non-blocking `time.sleepAsync`.
- Promise handles remain local, single-owner values; they cannot be passed between
  functions or stored in struct fields.
- A promise cannot resolve to another promise.
- Runtime traps that escape an async function are not converted into an error result.
  Catch expected errors inside the async function with `try/catch`.

Allocations made on worker threads are protected from collection while any worker
task is queued or running. When the final task exits, those allocations become
collectible again; completed promise results remain protected by their registered GC
roots. A continuously busy worker pool can therefore defer reclamation until it becomes
idle, but worker allocations are no longer pinned until process shutdown.

Async execution is available without an extra import. The compiler links the native
container runtime automatically when an async function is called.
