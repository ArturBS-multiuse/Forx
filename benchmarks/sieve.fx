import "std";
import "array";

var limit int = 5000000;
var flags int[] = array.newInt(limit + 1);
var i int = 2;
for i = 2; i <= limit; i++ {
    flags[i] = 1;
}

var p int = 2;
var multiple int = 0;
for p = 2; p * p <= limit; p++ {
    if flags[p] == 1 {
        multiple = p * p;
        while multiple <= limit {
            flags[multiple] = 0;
            multiple += p;
        }
    }
}

var count int = 0;
for i = 2; i <= limit; i++ {
    if flags[i] == 1 {
        count++;
    }
}
std.println(count);
trash flags;
