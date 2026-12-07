// Conditionals and loops. Loop variables used in `for i = ...` must be declared first.
import "std";

var sum int = 0;
var i int = 0;

// while loop
while i < 5 {
    sum += i;
    i++;
}

// for loop
for i = 0; i < 3; i++ {
    sum += i;
}

if sum == 13 {
    std.println("sum is 13");
} else if sum > 13 {
    std.println("sum is above 13");
} else {
    std.println("sum is below 13");
}
