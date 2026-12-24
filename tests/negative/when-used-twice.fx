import std;

async func ready() int {
    return 7;
}

var value int:promisse = ready();
when value {
    std.println(value);
}
when value {
    std.println(value);
}
