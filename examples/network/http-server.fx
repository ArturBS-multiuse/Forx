// Serves GET /hello on 127.0.0.1:18080 for two requests, then exits.
// Test it from another terminal:  curl http://127.0.0.1:18080/hello
import "std";
import "net";
import "net/http";

http.routeAdd("GET", "/hello", 200, "hello from forx\n");

var listener int = net.tcpSocket();
net.bind(listener, "127.0.0.1", 18080);
net.listen(listener, 8);

var served int = 0;
while served < 2 {
    var client int = net.accept(listener);
    http.dispatch(client, "GET", "/hello");
    net.close(client);
    served++;
}
net.close(listener);
std.println("served 2 requests");
