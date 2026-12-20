# Time

Forx 1.3.00 introduces a builtin `time` namespace on Linux x86-64 and Windows
x86-64.

## Importing

```forx
import time;
time.sleep(250);
```

Durations are expressed in **milliseconds**. The following functions are
equivalent blocking delays:

- `time.sleep(milliseconds)`
- `time.delay(milliseconds)`
- `time.sleepMs(milliseconds)`

Selective imports and aliases are supported:

```forx
from time import sleep as pause;

pause(100);
```

These calls block the current thread. They are not asynchronous and do not
provide an event loop, Promise, task scheduler, or cooperative yielding.
Use them for simple timing and pacing only. Do not use blocking delays in
latency-sensitive server loops or expect them to allow other Forx work to
progress on the same thread.
