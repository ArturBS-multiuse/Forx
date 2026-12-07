// A *int parameter receives an integer variable by address. Assign through it with &name.
import "std";

func increment(value *int) {
    &value += 1;
    trash value;
}

var number int = 41;
increment(number);
std.println(number);
