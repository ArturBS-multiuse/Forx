import std;
import time;

struct Player {
    health int;
}

func cleanup() void {
    std.println("defer:cleanup");
}

func increment(value *int) void {
    &value += 1;
    trash value;
}

var reserved int = @12;
std.println(reserved);

var number int = 41;
increment(number);
std.println(number);
time.sleep(0);

var i int = 0;
while i < 6 {
    i++;
    if i == 2 {
        continue;
    }
    if i == 5 {
        break;
    }
    std.println(i);
}

var j int = 0;
for j = 0; j < 4; j++ {
    if j == 1 {
        continue;
    }
    std.println(j);
}

var state string = "ready";
compare state {
    "ready" -> {
        std.println("matched ready");
    };
    "failed" -> {
        std.println("unexpected failed");
    };
    noone -> {
        std.println("unexpected fallback");
    };
}

state = "unknown";
compare state {
    "ready" -> {
        std.println("unexpected ready");
    };
    noone -> {
        std.println("matched fallback");
    };
}

try {
    defer cleanup();
    var invalid int = 10 / 0;
} catch error as problem {
    if problem == E045 {
        std.println("caught E045");
    }
}

var player Player;
player.health = 18;
try with player as p {
    defer cleanup();
    p.health = p.health / 0;
} catch error as problem {
    if problem == E045 {
        std.println("caught with E045");
    }
}
std.println(player.health);
