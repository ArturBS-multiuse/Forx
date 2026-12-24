import std;

type UserId = IntegerBase;
type IntegerBase = int;
type UserName = string;
type ScoreList = int[];

struct UserProfile {
    level int;
}

type Profile = UserProfile;

var id UserId = 42;
var name UserName = "typed";
var profile Profile;
profile.level = 7;
std.println(id);
std.println(name);
std.println(profile.level);
