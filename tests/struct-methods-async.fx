import std;

struct Counter {
    value int;

    async func addLater(delta int) int {
        self.value += delta;
        return self.value;
    }
}

var counter Counter;
counter.value = 10;
var result int:promisse = counter.addLater(7);
std.println(await result);
