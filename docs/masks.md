# Transformation masks

Transformation masks evaluate an expression against an input value before the
value is stored in a variable. They are checked by the compiler and work on
both native targets.

## Inline masks

Use the output type followed by a colon and an expression containing the
placeholder `self`:

```forx
import str;
import array;

var chars string[]:str.splitAllChars(self) = "Hello";
var len int:array.len(self) = chars;
```

The initializer is evaluated once and stored in a hidden temporary. Every
occurrence of `self` in the mask expression refers to that same input value.
The expression is then evaluated, type-checked, and its result is stored in the
declared variable.

The type before the colon is the type of the transformed result, not the type
of the original initializer.

## Reusable masks

A reusable mask is declared with the existing `vartype` declaration syntax:

```forx
import str;
import array;

var strlen vartype = int:array.len(str.splitAllChars(self));

var password string = "18273645";
var passlen strlen = password;
```

A mask declaration is compile-time metadata and must appear at module scope.
When a variable uses the mask name as its declared type, the compiler clones
the stored expression, binds `self` to the variable's initializer, and checks
the final expression against the mask's output type.

A reusable mask cannot currently be combined with extra pointer or array
modifiers on the mask name.

## Promises

A mask can transform the value produced by an awaited promise:

```forx
var content string:promise = readFile("config.txt");
var lines string[]:str.split(self) = await content;
```

The promise handle is consumed by `await`; the mask receives the resolved
`string`, not the promise handle. A promise cannot be passed directly to a
mask, copied, or reused after it has been awaited.

For compatibility with existing Forx source, both `:promise` and the
historical `:promisse` spelling are accepted as promise type suffixes.

## Builtin string splitting

Import `str` to use the string-to-array transformations:

| Function | Signature | Behavior |
| --- | --- | --- |
| `str.splitAllChars` | `(string) -> string[]` | Splits the string into one-byte strings. |
| `str.split` | `(string) -> string[]` | Splits on LF, preserves empty lines, and strips CR before LF. |

The current Forx string model is byte-oriented. Consequently,
`str.splitAllChars` splits UTF-8 input by byte rather than by Unicode code
point. This is consistent with the byte-based string length and substring
operations currently provided by the language.

Masks are expression templates, not bitwise masks. Every use is type-checked
against the actual initializer type and must produce the output type declared
in the mask.
