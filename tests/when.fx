import std;
import time;

struct Reader {
    content string;

    async func openFile(path string) string {
        time.sleep(250);
        return path + "-contents";
    }

    func load(path string) void {
        var file string:promisse = self.openFile(path);
        with self {
            when file {
                content = file;
                std.println("callback:" + content);
            }
        }
        std.println("load-returned");
    }
}

var reader Reader;
reader.load("file.txt");
std.println("main-continues");
