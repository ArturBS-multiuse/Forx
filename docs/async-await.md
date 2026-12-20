# Async Functions and Await

Forx 1.3.00 supports native asynchronous functions on Linux x86-64 and Windows x86-64. Async functions are scheduled on the existing bounded worker pool and return a typed `Future<T>` handle.

## Declaring an async function

Use `async func` followed by an explicit return type:

```forx
import time;

async func calculate(left int, right int) int {
    time.sleep(10);
    return left + right;
}
```

Calling an async function starts the task and immediately returns a `Future<T>`:

```forx
import std;

var first Future<int> = calculate(20, 22);
var second Future<int> = calculate(1, 41);

// Both tasks have already been scheduled before either result is awaited.
std.println(await first);
std.println(await second);
```

The result type is retained by the Future handle. `Future<void>` is supported for asynchronous functions that do not return a value.

## Awaiting a result

`await` is a prefix expression. It accepts a Future value and evaluates to its declared result type:

```forx
async func fetchLabel() string {
    return "ready";
}

var label Future<string> = fetchLabel();
std.println(await label);
```

Awaiting a Future blocks the current thread until that task completes. It does not suspend and resume the current function on an event loop. Multiple tasks can make progress concurrently while the caller waits.

An async function can await another async function:

```forx
async func inner() int {
    return 42;
}

async func outer() int {
    var result Future<int> = inner();
    return await result;
}

std.println(await outer());
```

Worker threads cooperatively execute queued work while awaiting nested tasks. This prevents a pool of workers from deadlocking solely because all workers are waiting for child tasks.

## Future ownership and cleanup

A Future is a single-use task handle:
- Initialize a `Future<T>` variable directly from an async function call.
- Await it at most once.
- Do not copy or alias it, pass it as an argument, store it in a struct, or box it into `any`.
- Do not discard an async call result as a standalone expression.

If a Future leaves its containing scope without being awaited, Forx waits for the task and releases its native handle during scope cleanup. This avoids leaking task handles and keeps the result rooted in the garbage collector for the lifetime of the Future.

The task result is registered as a GC root until the Future handle is consumed or cleaned up. Managed results such as strings therefore remain alive between task completion and `await`.

The current conservative collector does not scan worker-thread stacks. To avoid reclaiming live worker data, allocations made on worker threads are pinned and retained until process shutdown. Keep allocation-heavy asynchronous work bounded; long-running programs that allocate heavily inside async tasks can grow their retained heap.

## Runtime model and current limits

- Async calls use the existing four-worker native task pool. The pool is bounded; tasks are queued when all workers are busy.
- Function calls support up to six arguments, matching the existing container runtime ABI.
- Scalar `float64` async parameters and return values are not supported yet. Integer-like values, booleans, strings, pointers, and supported handles use the worker calling convention.
- Async functions require explicit return types. Nested `Future<Future<T>>` values are not supported.
- Future handles are local single-owner values; they cannot be passed between functions.
- Await is blocking. There is no event-loop scheduler, Promise chaining, cancellation API, async file/network I/O, or `time.sleepAsync`.
- Runtime traps that escape an async function are not converted into a Future error value. Use `try/catch` inside the async function for failures that must be handled there.

Async execution is available without an additional import. The compiler links the native container runtime automatically when an async function is called.
