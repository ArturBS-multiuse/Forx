// float64 arithmetic. Floats print with %g-style formatting.
import "std";

var radius float64 = 1.0;
var pi float64 = 3.14159;
var circumference float64 = 2.0 * pi * radius;

std.println(circumference);
std.println(radius / 4.0);
