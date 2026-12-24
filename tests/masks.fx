import std;
import str;
import array;

var chars string[]:str.splitAllChars(self) = "Hello";
var len int:array.len(self) = chars;
std.println(len);

var strlen vartype = int:array.len(str.splitAllChars(self));
var password string = "18273645";
var passlen strlen = password;
std.println(passlen);

var lines string[]:str.split(self) = "alpha\r\nbeta\ngamma";
std.println(array.len(lines));

async func loadConfig() string {
    return "first\nsecond";
}

var content string:promise = loadConfig();
var asyncLines string[]:str.split(self) = await content;
std.println(array.len(asyncLines));
