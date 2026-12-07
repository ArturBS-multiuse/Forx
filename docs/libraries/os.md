# os

Environment variables, time, processes, and file-system paths. The library is not builtin: install it with `frx install os`.

## Functions

| Function | Signature | Notes |
|---|---|---|
| `getenv` | `(name string) string` | Value of an environment variable, or `""` if unset. |
| `hasEnv` | `(name string) bool` | Whether the variable is set (even if empty). |
| `setEnv` | `(name string, value string) bool` | Sets a variable for this process and its children. |
| `cwd` | `() string` | Current working directory. |
| `hostname` | `() string` | Machine host name. |
| `pid` | `() int` | Process id. |
| `time` | `() int` | Unix time in seconds. |
| `monotonicMs` | `() int` | Milliseconds from a monotonic clock; use it to measure elapsed time. |
| `exists` | `(path string) bool` | Whether a file or directory exists. |
| `isDir` | `(path string) bool` | Whether the path is a directory. |
| `mkdir` | `(path string) bool` | Creates one directory (mode 0755); the parent must exist. |
| `remove` | `(path string) bool` | Removes a file or an empty directory. |
| `shell` | `(command string) int` | Runs a command with `/bin/sh` and returns its exit status, or `-1`. |
| `exit` | `(code int) void` | Ends the program with an exit status, flushing output. |

Strings returned by `cwd` and `hostname` are managed by the collector. `getenv` returns `""` rather than failing when the variable is missing.

## Example

```forx
import "std";
import "os";

var start int = os.monotonicMs();
var home string = os.getenv("HOME");
std.println(home);

if os.isDir("/tmp") {
    std.println("temporary directory is available");
}

var status int = os.shell("exit 3");   // 3
std.println(status);

var elapsed int = os.monotonicMs() - start;
std.println(elapsed >= 0);
```

`shell` runs its argument through the system shell. Never pass untrusted text to it.
