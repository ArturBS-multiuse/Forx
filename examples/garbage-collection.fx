// Memory is reclaimed automatically when values become unreachable.
// trash releases a reference right away instead of waiting for scope exit.
import "std";
import "array";

var values int[] = array.newInt(1024);
values[0] = 42;
std.println(values[0]);
trash values;
std.println("values released");
