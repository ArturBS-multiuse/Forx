# String and regular expression builtins

Forx 1.3.00 provides the builtin `string` namespace and its `string.regex` sub-namespace on Linux x86-64 and Windows x86-64. These modules are part of the compiler/runtime and do not require a package installation.

## Imports

Import the string functions:

```forx
import string;
string.trim("  Forx  ");
```

Import regular expressions separately:

```forx
import string.regex;
string.regex.search("order=AB123", "[A-Z]+[0-9]+");
```

Both modules support namespace aliases and selective imports:

```forx
import string as text;
import string.regex as rx;
from string import length as size, toLower as lower;
from string.regex import match as fullMatch;
```

## String operations

| Function | Signature | Behavior |
| --- | --- | --- |
| `string.length` | `(string) -> int` | Returns the number of bytes before the NUL terminator. |
| `string.contains` | `(string, string) -> bool` | Checks whether the second string occurs in the first. |
| `string.startsWith` | `(string, string) -> bool` | Checks a prefix. |
| `string.endsWith` | `(string, string) -> bool` | Checks a suffix. |
| `string.toLower` | `(string) -> string` | Returns an ASCII-lowercased copy. |
| `string.toUpper` | `(string) -> string` | Returns an ASCII-uppercased copy. |
| `string.trim` | `(string) -> string` | Removes leading and trailing C-locale whitespace. |
| `string.replace` | `(string, string old, string replacement) -> string` | Replaces all non-overlapping occurrences of a non-empty literal substring. An empty search string returns an unchanged copy. |
| `string.substring` | `(string, int start, int length) -> string` | Returns a byte slice. Negative start/length produce an empty string; out-of-range bounds are clamped. |

String operations use the current NUL-terminated string representation. Lengths and substring offsets are byte-based; they do not count Unicode code points or grapheme clusters. Case conversion is ASCII-only.

## Regular expressions

| Function | Signature | Behavior |
| --- | --- | --- |
| `string.regex.match` | `(string value, string pattern) -> bool` | True only when the pattern matches the complete value. |
| `string.regex.search` | `(string value, string pattern) -> bool` | True when the pattern matches any substring. |
| `string.regex.replace` | `(string value, string pattern, string replacement) -> string` | Replaces all non-overlapping matches. Captures and replacement backreferences are not available. |

The regex engine supports literal bytes, `.`, bracket classes and ranges (for example `[a-z]`), negated classes (`[^0-9]`), the escapes `\\d`, `\\w`, `\\s` and their uppercase negations, escaped newline/carriage-return/tab, the `^` and `$` anchors, and greedy `*`, `+`, and `?` quantifiers.

Groups, alternation, counted quantifiers, lookarounds, backreferences, flags, Unicode character properties, and capture extraction are not implemented. Patterns longer than 4,096 bytes are rejected. The engine also applies a fixed matching-step budget; a pattern that exceeds the budget is treated as having no match. Invalid patterns also produce no match rather than a compiler diagnostic.

## Runtime and portability notes

Returned strings are allocated through the Forx garbage-collected runtime. The builtin implementation is included in the GC runtime archive on both native targets, so no external regex library is required.
