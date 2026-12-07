// An empty variable reserves storage. @bytesreservados reports the size of the latest one.
// Scalars, strings, and arrays take 8 bytes; a struct takes 8 bytes per field.
import "std";

struct Point {
    x int;
    y int;
}

var point Point;
var pointBytes int = @bytesreservados;
var count int;
var countBytes int = @bytesreservados;
std.println(pointBytes);
std.println(countBytes);
