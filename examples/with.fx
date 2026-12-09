// "with" exposes struct fields inside a lexical block.
import "std";

struct Square {
    x int;
    y int;
}

struct Pointer {
    x int;
    y int;
}

var square Square;
square.x = 20;
square.y = 10;

var pointer Pointer;
pointer.x = 6;
pointer.y = 4;

with square {
    var half int = x / 2;
    std.println(half);

    // The alias keeps Pointer's fields explicit, so its x does not overlap Square.x.
    with pointer as p {
        var difference int = x - p.x;
        std.println(difference);
    }

    x = x + 1;
}

var pointerRef *Pointer = &pointer;
with pointerRef as p {
    std.println(p.x);
}

std.println(square.x + pointer.y);
trash pointerRef;
trash pointer;
trash square;
