// curl is a library module built on libcurl. A failed request returns "" and sets lastError().
// Set FORX_EXAMPLE_URL to choose the address; it defaults to example.com.
import "std";
import "os";
import "curl";

var url string = os.getenv("FORX_EXAMPLE_URL");
if url == "" {
    url = "https://example.com";
}

var body string = curl.get(url);
std.println(curl.status());
if body == "" {
    std.println(curl.lastError());
} else {
    std.println("received a response body");
}
