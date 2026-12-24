import std;
import time;
import net;
import container;
import array;
import str;

func multiply(left int, right int) int {
    return left * right;
}

func containerFinished() void {
    std.println("container-finished");
}

async func addLater(left int, right int) int {
    time.sleep(10);
    return left + right;
}

async func nestedResult() int {
    var child int:promisse = addLater(19, 23);
    return await child;
}

async func floatLater(value float64) float64 {
    return value + 0.5;
}

async func makeLines() string {
    return "alpha\nbeta";
}

async func noValue() void {
    time.sleep(0);
}

struct Completion {
    value int;

    async func calculate() int {
        time.sleep(250);
        return 40 + 2;
    }

    func register() void {
        var pending int:promisse = self.calculate();
        with self {
            when pending {
                value = pending;
                std.println("when-callback");
                std.println(value);
            }
        }
        std.println("registered");
    }
}

std.println(net.isIPv4("127.0.0.1"));
std.println(net.isIPv4("not-an-ip"));

var socket int = net.tcpSocket();
std.println(socket >= 0);
net.close(socket);

var worker Cont = multiply;
var run ContRun = worker.run(6, 7);
run.finish(containerFinished);
run.wait();
std.println(run.result());
run.release();

var nested int:promisse = nestedResult();
std.println(await nested);

var floating float64:promisse = floatLater(1.25);
std.println(await floating);

var source string:promisse = makeLines();
var lines string[]:str.split(self) = await source;
std.println(array.len(lines));
trash lines;

var idle void:promisse = noValue();
await idle;

var completion Completion;
completion.register();
std.println("main-continues");
