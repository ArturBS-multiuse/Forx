import "std";

struct Square {
    x int;
    y int;
}

struct Pointer {
    x int;
    z int;
}

var square Square;
var pointer Pointer;

with square {
    // This nested promotion is invalid because both contexts expose x.
    with pointer {
        std.println(x);
    }
}
