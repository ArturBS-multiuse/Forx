import std;

struct Child {
    value int;

    func add(amount int) int {
        self.value += amount;
        return self.value;
    }
}

struct Parent {
    child Child;

    func addToChild(amount int) int {
        return self.child.add(amount);
    }
}

var child Child;
child.value = 40;
var parent Parent;
parent.child = child;
std.println(parent.addToChild(2));
