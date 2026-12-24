import std;

async func calculate() int {
    return 42;
}

var result int:promisse = calculate();
if true {
    std.println(await result);
} else {
    std.println(await result);
}
