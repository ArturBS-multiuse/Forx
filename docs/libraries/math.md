# math

Integer and floating-point helpers. The library is not builtin: install it with `frx install math`.

Forx has no overloading, so each operation has an integer name and, where it differs, a float name with an `f` suffix.

## Functions

| Function | Signature | Notes |
|---|---|---|
| `abs` | `(x int) int` | Absolute value. |
| `absf` | `(x float64) float64` | Absolute value. |
| `min`, `max` | `(a int, b int) int` | Smaller or larger value. |
| `minf`, `maxf` | `(a float64, b float64) float64` | Float versions. |
| `clamp` | `(value int, low int, high int) int` | Limits `value` to `[low, high]`. |
| `clampf` | `(value float64, low float64, high float64) float64` | Float version. |
| `sign` | `(x int) int` | `-1`, `0`, or `1`. |
| `signf` | `(x float64) int` | `-1`, `0`, or `1`. |
| `seed` | `(value int) void` | Seeds the random generator. |
| `random` | `() int` | Pseudo-random integer from `rand()`. |
| `randomFloat` | `() float64` | Pseudo-random value in `[0, 1)`. |
| `sqrt` | `(x float64) float64` | Square root. |
| `pow` | `(base float64, exponent float64) float64` | `base` raised to `exponent`. |
| `exp`, `log`, `log10`, `log2` | `(x float64) float64` | `log` is the natural logarithm. |
| `sin`, `cos`, `tan` | `(x float64) float64` | Radians. |
| `asin`, `acos`, `atan` | `(x float64) float64` | Inverse trigonometry, radians. |
| `atan2` | `(y float64, x float64) float64` | Angle of the point `(x, y)`. |
| `sinh`, `cosh`, `tanh` | `(x float64) float64` | Hyperbolic functions. |
| `hypot` | `(x float64, y float64) float64` | `sqrt(x*x + y*y)` without overflow. |
| `fmod` | `(x float64, y float64) float64` | Remainder of `x / y`. |
| `floor`, `ceil`, `round` | `(x float64) float64` | Rounding to a whole value. |
| `isNaN`, `isFinite` | `(x float64) bool` | Floating-point classification. |
| `pi`, `e` | `() float64` | Constants π and Euler's number. |

There is no `cbrt`. Use `pow(x, 1.0 / 3.0)` for the cube root of a positive number.

## Example

```forx
import "std";
import "math";

var distance float64 = math.hypot(3.0, 4.0);   // 5
var angle float64 = math.atan2(1.0, 1.0);      // pi / 4
var health int = math.clamp(120, 0, 100);      // 100

std.println(distance);
std.println(health);
std.println(math.floor(2.9));                   // 2
```

Integer `abs` of the smallest `int` overflows, as it does in C.
