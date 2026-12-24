async func work() int {
    return 1;
}
var future Future<int> = work();
std.println(await *(&future));
