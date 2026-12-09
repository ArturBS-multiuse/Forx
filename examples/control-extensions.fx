import "std";

struct Player {
    health int;
}

func divide(value int, divisor int) int {
    return value / divisor;
}

func cleanup() {
    std.println("defer ran");
}

var i int = 0;
while i < 10 {
    i++;
    if i == 7 {
        break;
    }
    if i == 4 {
        continue;
    }
    std.println(i);
}

var j int = 0;
for j = 0; j < 6; j++ {
    if j == 2 {
        continue;
    }
    if j == 5 {
        break;
    }
    if j == 4 {
        std.println("for continue: 4");
    }
}

var state string = "good";
compare state {
    "good" -> {
        std.println("matched good");
    };
    "bad" -> {
        std.println("matched bad");
    };
    "normal" -> {
        std.println("matched normal");
    };
    noone -> {
        std.println("matched noone");
    };
}

state = "unknown";
compare state {
    "good" -> {
        std.println("unexpected good");
    };
    noone -> {
        std.println("matched noone");
    };
}

var result int = 0;
try {
    defer cleanup();
    result = 10 / 0;
} catch error as e {
    if e == E045 {
        std.println("caught E045");
    }
}

var player Player;
player.health = 18;
try with player as p {
    defer cleanup();
    p.health = divide(p.health, 0);
} catch error as e {
    if e == E045 {
        std.println("caught with E045");
    }
}
std.println(player.health);
