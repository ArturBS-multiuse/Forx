import "std";

// Exercises ordered integer-case dispatch and the noone fallback.
var state int = 0;
var i int = 0;
var total int = 0;
while i < 8000000 {
    compare state {
        0 -> { total += 1; };
        1 -> { total += 2; };
        2 -> { total += 3; };
        3 -> { total += 4; };
        4 -> { total += 5; };
        5 -> { total += 6; };
        6 -> { total += 7; };
        7 -> { total += 8; };
        noone -> { total += 100; };
    }
    state += 1;
    if state == 8 {
        state = 0;
    }
    i++;
}
std.println(total);
