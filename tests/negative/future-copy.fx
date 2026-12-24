async func work() int {
    return 1;
}
var first Future<int> = work();
var second Future<int> = first;
