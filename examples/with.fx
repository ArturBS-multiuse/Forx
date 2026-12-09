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

struct Color {
    red int;
    green int;
}

func squareTotal(value Square) int {
    with value {
        return x + y;
    }
}

var square Square;
square.x = 20;
square.y = 10;

var pointer Pointer;
pointer.x = 6;
pointer.y = 4;

var color Color;
color.red = 2;
color.green = 3;

with square {
    var half int = x / 2;
    std.println(half);

    // Disjoint fields can be promoted by nested with blocks.
    with color {
        var total int = x + red;
        std.println(total);
    }

    // The alias keeps Pointer's fields explicit, so its x does not overlap Square.x.
    with pointer as p {
        var difference int = x - p.x;
        std.println(difference);
    }

    x = x + 1;
}

var pointerRef *Pointer = &pointer;
with pointerRef {
    x = x + 3;
}
with pointerRef as p {
    std.println(p.x);
}

std.println(squareTotal(square));
std.println(square.x + pointer.y);
trash pointerRef;
trash pointer;
trash square;
