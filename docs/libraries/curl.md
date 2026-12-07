# curl

HTTP and HTTPS client built on libcurl. The library is not builtin: install it with `frx install curl`.

Requests follow redirects, time out after 30 seconds, and send the user agent `Forx-curl/0.1.00`.

## Functions

| Function | Signature | Notes |
|---|---|---|
| `get` | `(url string) string` | Response body of a GET request. |
| `post` | `(url string, body string, contentType string) string` | POST with a body and a `Content-Type` header. |
| `request` | `(method string, url string, body string, contentType string) string` | Any method. Pass `""` for `body` or `contentType` when not needed. |
| `status` | `() int` | HTTP status of the last request, or `0` if it did not complete. |
| `lastError` | `() string` | Error message of the last request, or `""`. |

A request that fails at the transport level (for example, a refused connection) returns `""`, sets `status()` to `0`, and sets `lastError()`. An HTTP error such as 404 returns its body and sets `status()` to the code.

Last-status and last-error values are process-wide. Do not share one `curl` handle between concurrent requests.

## Example

```forx
import "std";
import "curl";

var body string = curl.get("https://example.com");
if body == "" {
    std.println(curl.lastError());
} else {
    std.println(curl.status());   // 200
}

var reply string = curl.post("https://example.com/api", "{\"ok\":true}", "application/json");
std.println(curl.status());
```

## Requirements

Install the libcurl development package so that `libcurl.so` exists, for example `libcurl4-openssl-dev` (Debian and Ubuntu) or `libcurl-devel` (Fedora). The module declares the libcurl functions it uses itself, so curl headers are not needed.
