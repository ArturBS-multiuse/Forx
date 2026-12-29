import std as console;
import string as text;
from string import length as size, toUpper as upper;

func add(left int, right int) int {
    return left + right;
}

func factorial(value int) int {
    if value <= 1 {
        return 1;
    }
    return value * factorial(value - 1);
}

var amount int = 19;
var rate float64 = 2.5;
var enabled bool = true;
var label string = "Forx language";

console.println(add(amount, 23));
console.println(factorial(5));
console.println(rate * 2.0);
console.println(enabled);
console.println(upper(text.trim("  hello forx  ")));
console.println(size(label));
console.println(text.substring(label, 5, 8));
console.println(text.contains(label, "language"));
