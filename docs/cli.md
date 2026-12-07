# Command-line tools

Forx ships two commands: `forx` (the compiler) and `frx` (project and library manager).

## forx

```bash
forx run program.fx                 # compile to a temporary executable and run it
forx build program.fx -o program    # write a native executable
forx build program.fx --emit-asm    # also keep program.s
forx build program.fx --static      # static linking (not with net imports)
forx build program.fx --strip       # strip symbols
forx check program.fx               # parse and type-check only
forx --version
forx --help
```

Source files may use `.fx` (preferred), `.frx`, or the legacy `.fg`.

Errors print `line:column CODE`. Set `FORX_VERBOSE=1` to also print the message. Codes are in [error-table.md](error-table.md).

## frx

| Command | Purpose |
|---|---|
| `frx init [dir] [--name N] [--force]` | Create a project: `main.fx`, `moma`, `fxm/`, `build/`. |
| `frx run [source]` | Compile and run the project (default `main.fx`). |
| `frx build [source] [-o out] [--emit-asm]` | Build the project executable into `build/`. |
| `frx install [module ...] [--force]` | Copy modules from `moma` (or the named ones) into `fxm/`. `--force` replaces existing copies. |
| `frx libs sync` | Clone ForxLibs, or update it with `git pull --ff-only`. |
| `frx libs path` | Print the Modules Location. |
| `frx config` | Show the configuration. |
| `frx config set KEY VALUE` | Change a setting, such as `"Modules Location"`. |
| `frx config edit` | Edit settings interactively. |
| `frx doctor` | Check the compiler, `cc`, `as`, `git`, and the module library. |
| `frx command create\|delete\|list NAME [project]` | Manage shell shortcuts in `~/.local/bin`. |

### Typical session

```bash
frx libs sync
frx init my-app && cd my-app
# add the dependencies to moma, then:
frx install
frx run
```

### Environment variables

| Variable | Effect |
|---|---|
| `FORX_COMPILER` | Path to the `forx` executable that `frx` uses. |
| `FORX_VERBOSE` | `1` adds the message text to compiler errors. |
| `FX_MODULES` | Extra module search paths, separated by `:`. |
| `FRX_BIN_DIR` | Where `frx command` places shortcuts (default `~/.local/bin`). |
| `XDG_CONFIG_HOME` | Parent of the `forx/config.json` settings file. |
| `CC` | C compiler for native module code (default `cc`). |
| `LIBRARY_PATH` | Extra link search directories (for example, a local `libcurl.so`). |

## Installed executable and runtime layout

On the default Linux x86-64 installation, `install.sh` places the compiler as a real executable
at `/usr/local/bin/forx` (not a symlink). The `frx` manager is installed at
`/usr/local/bin/frx`. Static runtime archives are stored in `/usr/local/lib/forx` and discovered
relative to the compiler executable. For a custom prefix, the default layout is `<prefix>/bin`
and `<prefix>/lib/forx`. Set `FORX_RUNTIME_DIR` when the runtime archive directory is customized.

Package builders can stage the same layout without modifying the host by setting `DESTDIR`:

```bash
DESTDIR="$PWD/pkgroot" ./install.sh --no-deps
```

The staged compiler will be at `pkgroot/usr/local/bin/forx` and its runtime archives at
`pkgroot/usr/local/lib/forx`.
