import std;

struct Counter {
    value int;
}

async func addLater(counter Counter, delta int) int {
    counter.value += delta;
    return counter.value;
}

var counter Counter;
counter.value = 10;
var result int:promisse = addLater(counter, 7);
std.println(await result);
