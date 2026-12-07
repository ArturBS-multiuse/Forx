# Module system

## Importing

```forx
import "std";        // builtin: printing and console input
import "array";      // builtin: dynamic integer arrays
import "fs";         // builtin: files
import "container";  // builtin: worker-pool containers
import "net";        // builtin: sockets (also net/tls, net/http, net/websocket)
import "math";       // library: install with frx (see libraries/math.md)
import "os";         // library: install with frx (see libraries/os.md)
import "curl";       // library: install with frx (see libraries/curl.md)
import "mymodule";   // your own module file or directory
```

Calls are qualified with the module name: `std.println`, `math.sqrt`, `os.getenv`, `curl.get`.

`math`, `os`, and `curl` are not builtin. Importing them without installing them produces `E020`.

## Where modules are found

For `import "name"`, the compiler searches, in order:

1. `name.fx` (or `.frx`, `.fg`) next to the importing file.
2. `name/main.fx` next to the importing file.
3. `name/main.fx` under each search path: `fxm/` in the project, the Modules Location, and any directories listed in `FX_MODULES` (separated by `:`).

`import "name/symbol"` imports one function from a module when the whole module is not imported.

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

## Native code and extern functions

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

Every `extern` needs an explicit return type; use `void` for none.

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
