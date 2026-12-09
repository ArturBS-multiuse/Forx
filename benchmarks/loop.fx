import "std";

var i int = 0;
var total int = 0;
while i < 30000000 {
    total += 1;
    i++;
}
std.println(total);
