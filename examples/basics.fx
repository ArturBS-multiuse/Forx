// Basic types: int, float64, bool, string. Variables are declared with `var name type = value;`.
import "std";

var count int = 7;
var ratio float64 = 2.5;
var ready bool = true;
var label string = "Forx";

std.println(count);
std.println(ratio);
std.println(ready);
std.println(label);

// Functions declare their parameter and return types.
func double(x float64) float64 {
    return x * 2.0;
}

var value float64 = double(2.5);
std.println(value);
std.println(value == 5.0);
