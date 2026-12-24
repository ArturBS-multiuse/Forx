import std;

async func ready() int {
    return 7;
}

var value int:promisse = ready();
var index int = 0;
while index < 2 {
    when value {
        std.println(value);
    }
    index++;
}
