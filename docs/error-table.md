# Error table

Forx 1.0.01. Compiler diagnostics are compact on purpose.

## Diagnostic format

Standard error shows one line per error:

```text
line:column CODE
```

For example, `2:11 E030` means the error is at line 2, column 11, and is an unknown or duplicate name.

Set `FORX_VERBOSE=1` to add the internal message on the next line:

```bash
FORX_VERBOSE=1 forx check program.fx
```

```text
2:11 E030
  unknown function 'gc.collect': the gc and memory namespaces were removed in Forx 1.0.01; ...
```

Read the code first. The message is the fastest way to find the exact cause.

## Compile-time codes

| Code | Category | Typical cases | Example |
|---|---|---|---|
| `E001` | Lexical | Unexpected character; unknown escape sequence. | `var x int = 1 # 2;` |
| `E002` | Unterminated | Unclosed string or block comment. | `std.println("open);` |
| `E003` | Numeric literal | Integer or float literal out of range. | `var n int = 99999999999999999999;` |
| `E010` | Syntax | Missing `;` or `)`; malformed declaration; unsupported source extension; invalid `@` reservation syntax; a call that is not a named function. | `var x int = @` |
| `E020` | Import and module | Module not found (for example, a library that is not installed); import cycle; bad selective import; a library function used without its `import`. | `import "math";` without `frx install math` |
| `E030` | Name and declaration | Duplicate declaration; unknown variable, function, or type; removed namespaces. | `var p Pointt;` |
| `E031` | Member access | Field access on a value that is not a struct, or an unknown field. | `var a int = 1; a.x;` |
| `E032` | Type mismatch | Wrong initializer or assignment type; wrong argument count or type; operator used with the wrong types; bad extern signature. | `var s string = 1;` |
| `E033` | Return | A returned value that does not match the declared return type, such as returning a value from a `void` function. | `func f() void { return 1; }` |
| `E040` | Array and index | Indexing a value that is not a typed dynamic array; wrong `append`; bad index type. | `var n int = 5; n[0];` |
| `E041` | Pointer and null | Dereferencing a non-pointer. | `var p int = 5; *p;` |
| `E050` | Networking | Network, TLS, HTTP, or WebSocket API misuse. | `net.tcpSocket("x")` |
| `E060` | Build and link | `--static` with network imports; linker or native-runtime compilation failed. | `forx build --static net.fx` |
| `E061` | Output file | Cannot write the executable or assembly file. | `forx build a.fx -o /root/x` |
| `E070` | Command line | Unknown option or command. | `forx build --nope` |
| `E999` | Unclassified | No specific category matched. Report it if you see it on valid code. | |

## Runtime trap codes

Unhandled runtime checks stop the program and print `0:0 CODE`, because generated code does not keep source locations. Inside a `try` block, the same runtime traps are delivered to `catch error as name` instead of terminating the program.

| Code | Meaning | Typical fix |
|---|---|---|
| `E042` | Array index out of bounds. | Check `array.len` before indexing. |
| `E043` | Null reference or dereference. | Initialize the pointer or check for `null`. |
| `E044` | Allocation failed or size invalid. | Reduce the size or check for negative sizes. |
| `E045` | Integer overflow or division by zero. | Guard the divisor. |
| `E046` | Negative argument to `sleepMs`. | Pass a non-negative duration. |

## The error value

`error` is a nullable value type. `null` means no error. `E###` is an error literal:

```forx
import "std";

var err error = null;
err = E032;
if err != null {
    std.println(err);   // prints E032
}
if err == E032 {
    std.println("type mismatch handled");
}
```

Not every library function returns `error` yet.

## Reporting a code

Include the code, the line and column, the Forx version (`forx --version`), and the smallest program that shows it. Codes are stable within a minor version. A new diagnostic that does not fit a category is reported as `E999` until it gets one.
