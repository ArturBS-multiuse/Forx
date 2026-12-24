import std;

struct Counter {
    value int;

    async func echo(delta int) int {
        return delta;
    }
}

var counter Counter;
var result int:promisse = counter.echo(17);
std.println(await result);
