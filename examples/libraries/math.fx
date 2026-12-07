// math is a library module (install with frx). Integer and float helpers have distinct names.
import "std";
import "math";

std.println(math.sqrt(81.0));
std.println(math.pow(2.0, 10.0));
std.println(math.abs(-9));
std.println(math.minf(3.5, 2.25));
std.println(math.clamp(12, 1, 10));
std.println(math.isFinite(1.0));
std.println(math.floor(2.9));
std.println(math.hypot(3.0, 4.0));
