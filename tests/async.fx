import std;
import time;

async func addLater(left int, right int) int {
    time.sleep(5);
    return left + right;
}

async func textLater(value string) string {
    time.sleep(2);
    return value + "-ready";
}

async func nestedWork() int {
    var child Future<int> = addLater(19, 23);
    return await child;
}

async func noValue() void {
    time.sleep(0);
}

async func shortWork(value int) int {
    time.sleep(1);
    return value;
}

var first Future<int> = addLater(20, 22);
var second Future<int> = addLater(1, 41);
var third Future<string> = textLater("async");
var fourth Future<int> = shortWork(7);

std.println(await first);
std.println(await second);
std.println(await third);
std.println(await fourth);
std.println(await nestedWork());

var voidTask Future<void> = noValue();
await voidTask;

{
    var pending Future<int> = shortWork(99);
}
std.println("scope-cleanup-ok");
