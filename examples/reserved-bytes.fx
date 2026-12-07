// @N reserves N bytes of stack-frame storage for the declared variable.
import "std";

var num int = @12;       // reserve 12 bytes; the int value is initially zero
var next int = 42;

std.println(num);
std.println(next);
