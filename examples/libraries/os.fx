// os is a library module: environment, time, and file-system helpers.
import "std";
import "os";

std.println(os.exists("/"));
std.println(os.isDir("/nonexistent-forx-path"));
std.println(os.shell("exit 3"));
os.setEnv("FORX_EXAMPLE", "on");
std.println(os.getenv("FORX_EXAMPLE"));
