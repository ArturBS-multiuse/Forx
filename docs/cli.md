# Command-line interface

Forx ships one CLI executable with two command names: `forx` and `frx`.
The installer places the executable at `forx` and creates `frx` as a symlink to it.
Both names support the same commands; `frx` is kept as a compatibility alias.

## Commands

### Project management

```bash
forx init [dir] [--name NAME] [--force]
forx install [module ...] [--force]
forx run [source]
forx build [source] [-o output] [--emit-asm] [--static] [--strip]
forx libs sync
forx libs path
forx config
forx config set "Modules Location" /path/to/ForxLibs
forx config edit
forx doctor
forx command create NAME [project]
forx command delete NAME
forx command list [NAME]
```

Every project contains:

- `main.fx`: the default program.
- `moma`: the JSON dependency manifest.
- `fxm/`: installed project modules.
- `build/`: generated executables and native module objects.

A new project can be created with either command name:

```bash
forx init hello
cd hello
```

The generated `moma` manifest uses this format:

```json
{
  "manifestVersion": 1,
  "name": "hello",
  "version": "0.1.0",
  "dependencies": {
    "math": {}
  }
}
```

Add modules under `dependencies` and install them:

```bash
forx install
forx run
forx build
```

The first install automatically downloads the official
[ForxLibs](https://github.com/ArturBS-multiuse/ForxLibs) repository. Later installs update that
checkout when a project needs a module that is not already installed. The same workflow works
with `frx`:

```bash
frx init hello
cd hello
frx install math
frx run
```

`install` reads dependency names from `moma`. Explicit module names can also be installed
without first adding them to the manifest. `--force` replaces an already installed module.
Modules are copied from the official ForxLibs checkout into the project's `fxm/` directory.
A custom `Modules Location` can point to a local module directory or a Git checkout.

When `run` or `build` is used inside a project (a directory containing `moma`), the CLI
resolves missing manifest dependencies, compiles each installed module's native sources from
`module.json`, and passes the resulting object files and native link libraries to the compiler.
The executable produced by `build` is placed in `build/` by default.

### Compiler commands

Outside a project, the compiler commands operate directly on source files:

```bash
forx run program.fx
forx build program.fx -o program
forx build program.fx --emit-asm
forx build program.fx --static
forx build program.fx --strip
forx check program.fx
forx --version
forx --help
```

Source files may use `.fx` (preferred), `.frx`, or the legacy `.fg` extension.

Inside a project, `forx run`, `forx build`, `frx run`, and `frx build` use the project
workflow so that installed native modules are compiled and linked automatically. Supplying a
source path selects a different project entry file.

## Module repository and configuration

`forx libs sync` optionally downloads or updates the official
[ForxLibs](https://github.com/ArturBS-multiuse/ForxLibs) repository ahead of time. It is not
required before `forx install`: module installation fetches the repository automatically when
the required module is missing from the local checkout. Existing Git checkouts are updated with
`git pull --ff-only`.

The default Modules Location is:

```text
~/.local/share/forx/modules
```

Override it with:

```bash
forx config set "Modules Location" /absolute/path/to/ForxLibs
```

The configuration file is `$XDG_CONFIG_HOME/forx/config.json`, or
`~/.config/forx/config.json` when `XDG_CONFIG_HOME` is not set.

## Environment variables

| Variable | Effect |
|---|---|
| `FORX_COMPILER` | Override the executable used by the project manager. |
| `FORX_VERBOSE` | Set to `1` to show detailed compiler diagnostics. |
| `FX_MODULES` | Additional module search paths, separated by `:`. |
| `FRX_BIN_DIR` | Directory used by `forx command` for shell shortcuts (default `~/.local/bin`). |
| `XDG_CONFIG_HOME` | Parent directory of the Forx configuration directory. |
| `XDG_DATA_HOME` | Parent directory used for the default Modules Location. |
| `CC` | C compiler for native module sources (default `cc`). |
| `LIBRARY_PATH` | Additional native library search directories. |

## Installation layout

On Linux x86-64, `install.sh` installs:

- `<prefix>/bin/forx`: compiler and project manager.
- `<prefix>/bin/frx`: symlink to `forx`.
- `<prefix>/lib/forx/`: static runtime archives.

The default prefix is `/usr/local`. Runtime archives are discovered relative to the real
executable path. Set `FORX_RUNTIME_DIR` when using a custom runtime archive directory.

Package builders can stage an installation without modifying the host:

```bash
DESTDIR="$PWD/pkgroot" ./install.sh --no-deps
```

The staged commands are placed in `pkgroot/usr/local/bin/`, and runtime archives are placed in
`pkgroot/usr/local/lib/forx/`.
