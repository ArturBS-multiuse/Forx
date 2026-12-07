// Structs group named fields. A struct variable is stored by value.
import "std";

struct Point {
    x int;
    y int;
}

var point Point;
point.x = 19;
point.y = 23;
std.println(point.x + point.y);
trash point;
