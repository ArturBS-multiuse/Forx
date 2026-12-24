import std;
import time;

async func ready() int {
    return 42;
}

var answer int:promisse = ready();
time.sleep(250);
std.println("before-when");
when answer {
    std.println(answer);
}
std.println("after-when");
