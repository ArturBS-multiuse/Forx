# Module system

## Import syntax

A module can be imported by its quoted path (legacy syntax) or by an unquoted module name:

```forx
import "std";          // legacy quoted syntax
import std;             // builtin module
import os;              // installed ForxLibs module
import curl as c;       // module namespace alias
import fib.fx;          // explicit local source file
import "lib/fib.frx";   // explicit quoted source path
```

A normal module import exposes functions through its module namespace. A namespace alias changes only the local prefix:

```forx
import curl as c;
c.get("https://example.com");
```

A single module can also expose selected functions directly with `from ... import`:

```forx
from os import shell, time;
from os import shell as sh, time as t;
from os import shell as sh;
sh("echo hello");
t();
```

Each selected function is imported into the current source under its original name or its alias. The module remains available by its original namespace as well.

Both `.fx` and `.frx` are supported source-file extensions. The compiler also retains the legacy `.fg` extension. Quoted imports such as `import "module/function"` remain supported for backwards compatibility.

Import declarations may end with a semicolon. The semicolon may be omitted when the next declaration starts on a new line.

## Source functions and extern declarations

Functions defined in an imported Forx source file are available through that module's namespace. An `extern func` declaration in the importing source can bind to a matching function implementation in an imported source module:

```forx
// fib.fx
func fib(n int) int {
    if (n <= 1) {
        return n;
    }
    return fib(n - 1) + fib(n - 2);
}
```

```forx
// main.fx
import fib.fx;

extern func fib(n int) int;

std.println(fib(10));
```

The compiler binds the declaration to an imported Forx function with the same name and compatible signature. If no matching source implementation is imported, `extern func` retains its native C FFI meaning described below.

## Builtin modules

```forx
import std;       // printing and console input
import array;     // dynamic arrays
import fs;        // filesystem
import container; // worker-pool containers
import net;       // sockets (also net/tls, net/http, net/websocket)
```

Builtin module namespaces can also be aliased, for example `import std as console;` or `import net as network;`.

## Where modules are found

For `import "name"` or `import name`, the compiler searches, in order:

1. An explicit source path such as `name.fx` or `lib/name.frx`, relative to the importing file.
2. `name.fx`, `name.frx`, or legacy `name.fg` next to the importing file.
3. `name/main.fx` (or `.frx`, `.fg`) next to the importing file.
4. `fxm/name/main.fx` in the project.
5. `name/main.fx` and `name.fx` under the configured Modules Location and any directories listed in `FX_MODULES`.

`import "name/function"` is the legacy shorthand for importing one function. New code should prefer `from name import function`.

On Unix-like systems, entries in `FX_MODULES` are separated by `:`. On Windows, they are separated by `;`.

## Modules Location and ForxLibs

The Modules Location is where `frx install` reads library directories. The default is a local clone of the ForxLibs repository:

```text
~/.local/share/forx/ForxLibs      <- https://github.com/ArturBS-multiuse/ForxLibs
```

It is cloned the first time it is needed. Each library is a directory at the root of the repository.

```bash
frx libs sync                                       # clone or update
frx config set "Modules Location" ~/src/ForxLibs    # use another checkout
frx config set "Modules Location" https://example.com/forx-libs   # HTTPS packages (see below)
```

A web Modules Location serves packages as `{base}/{name}/{version}.zip`. Each dependency in `moma` must then give a `sha256`. Plain HTTP is rejected.

## moma manifest

```json
{
  "manifestVersion": 1,
  "name": "my-app",
  "version": "0.1.0",
  "dependencies": {
    "math": {},
    "mymodule": { "version": "1.0.0" }
  }
}
```

A dependency value may be `{}`, `{ "version": ... }`, or `{ "url": ..., "sha256": ... }` for a remote package.

## Native C functions

A module can call C code through `extern` declarations. The declaration gives the Forx signature; the C function has the name `forx_<module>_<name>`:

```forx
// fxm/cmath/main.fx
extern func sqrt(x float64) float64;
```

```c
// fxm/cmath/native.c
#include <math.h>
double forx_cmath_sqrt(double x) { return sqrt(x); }
```

Every native C `extern` needs an explicit return type; use `void` for none.

Supported types across the boundary:

- parameters and returns: `int`, `bool`, `string`, pointers, struct and array handles, and `float64`;
- at most six integer-class parameters and eight `float64` parameters per function;
- `any` and `ContRun` are not allowed.

Integer and boolean results should be returned from C as `long long` so the whole 64-bit result is valid. Strings returned from C must be allocated with `forx_gc_alloc` (declared as `void *forx_gc_alloc(size_t)`), or point to memory that lives for the program.

## Native module build

`module.json` describes the native part:

```json
{ "name": "cmath", "native_sources": ["native.c"], "link": ["m"] }
```

`frx` compiles `native_sources` (or every `native/*.c` file when the list is missing) with `-std=c11 -O2 -fPIC -pthread -Wall -Wextra` and links the listed libraries with `-l`. Only `frx run` and `frx build` compile native code; `forx run` on a file that depends on native modules does not.
