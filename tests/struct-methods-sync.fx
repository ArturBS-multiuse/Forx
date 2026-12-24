import std;

struct Counter {
    value int;

    func add(delta int) int {
        self.value += delta;
        return self.value;
    }

    func reset() void {
        self.value = 0;
    }
}

var counter Counter;
counter.value = 10;
std.println(counter.add(5));
counter.reset();
std.println(counter.value);
