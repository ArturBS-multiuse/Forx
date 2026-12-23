# Garbage collector

Forx uses a conservative mark-and-sweep collector for memory the runtime allocates.

## Behavior

- At startup the runtime reserves 1 MiB for collector metadata. The managed heap grows on demand; the reservation is not a cap on application allocations.
- Collection runs when the allocation threshold is reached. Unreachable managed objects are reclaimed.
- Roots are the stack and the CPU registers saved at collection time, so values held in registers are kept alive.
- Local managed references are cleared when their scope ends.
- Worker-created objects are protected while any worker task is queued or running.
  Once the final worker task exits, they return to normal tracing and can be reclaimed.
- Completed async results remain visible through explicit GC roots for the lifetime
  of their promise handles.

## Conservative means approximate

The collector cannot tell a pointer from an integer that happens to look like one. A stale value on the stack can keep an object alive longer than needed. The collector does not move objects, so it does not fix dangling aliases, invalid pointer arithmetic, or every use-after-free. Write programs so that managed values are not used after their last reference is gone.

## What you control

You do not call the collector directly in Forx. `trash` releases a reference immediately, and clearing a variable lets the next collection reclaim its object. See [memory-model.md](memory-model.md).

The collector remains conservative and does not scan arbitrary worker stacks while
they are active. Collection is suspended during worker activity; worker allocations
are unpinned only after the task count returns to zero. Known gaps are listed in
[known-limitations.md](known-limitations.md).
