import std
import os
import os as o
from os import shell, time as t
import curl as c
import fib.fx

extern func fib(n int) int;

std.println(os.shell());
std.println(o.time());
std.println(shell());
std.println(t());
std.println(c.fetch());
std.println(fib(10));
