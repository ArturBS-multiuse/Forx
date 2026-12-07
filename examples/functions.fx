// Functions with parameters and return values, including recursion.
import "std";

func add(a int, b int) int {
    return a + b;
}

func factorial(n int) int {
    if n <= 1 {
        return 1;
    }
    return n * factorial(n - 1);
}

std.println(add(2, 5));
std.println(factorial(10));
