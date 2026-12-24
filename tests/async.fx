import std;
import time;
import string;

type IntPromise = int:promisse;
type FloatPromise = float64:promisse;

async func addLater(left int, right int) int {
    time.sleep(5);
    return left + right;
}

async func textLater(value string) string {
    time.sleep(2);
    return value + "-ready";
}

async func nestedWork() int {
    var child IntPromise = addLater(19, 23);
    return await child;
}

async func noValue() void {
    time.sleep(0);
}

async func shortWork(value int) int {
    time.sleep(1);
    return value;
}

async func floatWork(value float64) float64 {
    return value + 0.5;
}

async func buildLargeText() string {
    var value string = "";
    var index int = 0;
    while index < 1800 {
        value = value + "x";
        index++;
    }
    return value;
}

var first IntPromise = addLater(20, 22);
var second IntPromise = addLater(1, 41);
var third string:promisse = textLater("async");
var fourth IntPromise = shortWork(7);
var floating FloatPromise = floatWork(1.25);
var largeText string:promisse = buildLargeText();

std.println(await first);
std.println(await second);
std.println(await third);
std.println(await fourth);
std.println(await floating);
std.println(await nestedWork());
var generated string = await largeText;
std.println(string.length(generated));
time.sleep(10);
var extended string = generated + "z";
std.println(string.length(extended));

var voidTask void:promisse = noValue();
await voidTask;

{
    var pending IntPromise = shortWork(99);
}
std.println("scope-cleanup-ok");
