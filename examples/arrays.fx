// Dynamic integer arrays from the builtin array module.
import "std";
import "array";

var values int[] = array.newInt(2);
values[0] = 20;
values[1] = 22;
values = array.append(values, values[0] + values[1]);

std.println(values[2]);
std.println(array.len(values));

// Sum all elements with a loop.
var total int = 0;
var i int = 0;
for i = 0; i < array.len(values); i++ {
    total += values[i];
}
std.println(total);
trash values;
