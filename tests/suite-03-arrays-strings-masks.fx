import std;
import array;
import string;
import string.regex as rx;
import str;

type Score = int;
type Scores = int[];

var scores Scores = array.newInt(2);
scores[0] = 20;
scores[1] = 22;
scores = array.append(scores, scores[0] + scores[1]);

std.println(scores[2]);
std.println(array.len(scores));

var total int = 0;
var index int = 0;
while index < array.len(scores) {
    total += scores[index];
    index++;
}
std.println(total);

std.println(string.toLower("FORX"));
std.println(rx.match("user42", "^[a-z]+[0-9]+$"));
std.println(rx.replace("id=123;qty=8", "[0-9]+", "N"));

var chars string[]:str.splitAllChars(self) = "Forx";
std.println(array.len(chars));

var lines string[]:str.split(self) = "one\r\ntwo\nthree";
std.println(array.len(lines));

var strlen vartype = int:array.len(str.splitAllChars(self));
var token string = "snapshot";
var tokenLength strlen = token;
std.println(tokenLength);

try {
    var invalid int = scores[99];
} catch error as problem {
    if problem == E042 {
        std.println("handled E042");
    }
}

trash scores;
trash chars;
trash lines;
