// defer runs a void function when the current function returns (last in, first out).
// trash discards a value; for a File or container handle it also releases the resource.
import "std";

func closeSafely() {
    std.println("cleanup complete");
}

func report(value int) {
    std.println(value);
}

func runTask() {
    var snapshot int = 7;
    defer report(snapshot);     // the argument is evaluated now: 7
    defer closeSafely();        // runs first when runTask returns
    snapshot = 99;
    std.println("working");
    return;
}

var temporary int = 42;
trash temporary;
runTask();
