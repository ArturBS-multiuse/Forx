# net and net/http

Both modules are builtin. They are available with `import`, without `frx install`.

```forx
import "net";        // sockets
import "net/http";   // minimal HTTP/1.1 server helpers (requires net)
```

## Build requirement

Importing `net` links OpenSSL, so the development libraries must be present (`libssl-dev` on Debian and Ubuntu, `openssl-devel` on Fedora). `forx build` fails with `E060` otherwise.

## net: sockets

Descriptors are `int`. Functions return an `int` (a descriptor, a count, or a status); a negative value means failure. `isIPv4` returns `bool`.

| Function | Signature | Purpose |
|---|---|---|
| `tcpSocket` | `() int` | Create an IPv4 TCP socket. |
| `tcpSocket6` | `() int` | Create an IPv6 TCP socket. |
| `udpSocket` / `udpSocket6` | `() int` | Create a UDP socket (IPv4 / IPv6). |
| `bind` | `(fd int, ipv4 string, port int) int` | Bind an IPv4 address and port. |
| `bindHost` | `(fd int, host string, port int, family int) int` | Bind by host name; `family` is `4` or `6`. |
| `listen` | `(fd int, backlog int) int` | Start listening with a backlog. |
| `accept` | `(fd int) int` | Accept a connection and return the client descriptor. |
| `connect` | `(ipv4 string, port int) int` | Connect a TCP socket to an IPv4 address. |
| `connectHost` | `(host string, port int, family int) int` | Connect by host name. |
| `udpConnect` | `(ipv4 string, port int) int` | Set the peer of a UDP socket. |
| `udpConnectHost` | `(host string, port int, family int) int` | Set the peer by host name. |
| `send` / `sendAll` | `(fd int, buffer *int, length int) int` | Send bytes from a buffer (`sendAll` keeps sending until done). |
| `recv` / `recvFrom` | `(fd int, buffer *int, capacity int) int` | Receive into a buffer. |
| `sendTo` | `(fd int, host string, port int, buffer *int, length int, option int) int` | Send a UDP datagram to a host and port. |
| `setTimeout` | `(fd int, milliseconds int) int` | Set a socket timeout. |
| `shutdown` / `close` | `(fd int) int` | Shut down or close a descriptor. |
| `isIPv4` | `(text string) bool` | Whether `text` is a dotted IPv4 address. |

Buffer parameters are pointers (`*int`). Using `send`, `recv`, and similar functions needs a pointer value, which the `*int` type describes.

## Example: a two-request server

`examples/network/http-server.fx` serves `GET /hello`. Run it, then query it from another terminal:

```forx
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
```

```bash
curl http://127.0.0.1:18080/hello      # hello from forx
```

This example was run with a Python client (`urllib`), which received `200 hello from forx` twice.

## Limits

- `bind`, `connect`, and `udpConnect` take a dotted IPv4 string; use the `*Host` variants for host names or IPv6.
- Routes are fixed responses. Dynamic handlers are not part of this module yet.
- Connections are handled one at a time; there is no built-in thread pool for network I/O (see `container` for workers).
