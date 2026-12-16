#include "harness.hpp"
#include "core/web_form.hpp"

TEST(parses_request_head) {
  HttpRequestHead head;
  CHECK(parse_request_head("POST /ab12/submit-links HTTP/1.1\r\nHost: ps4\r\nContent-Length: 5\r\n\r\n", head));
  CHECK_EQ(head.method, std::string("POST"));
  CHECK_EQ(head.path, std::string("/ab12/submit-links"));
  CHECK_EQ(head.headers["content-length"], std::string("5"));
}

TEST(rejects_garbage_request) {
  HttpRequestHead head;
  CHECK(!parse_request_head("hello", head));
  CHECK(!parse_request_head("GET\r\n\r\n", head));
}

TEST(parses_urlencoded_form) {
  auto fields = parse_urlencoded("key=abc&links=https%3A%2F%2Fx%2Fa.pkg%0Ahttps%3A%2F%2Fx%2Fb.pkg");
  CHECK_EQ(fields["key"], std::string("abc"));
  CHECK(fields["links"].find("https://x/a.pkg\nhttps://x/b.pkg") == 0);
}

TEST(urlencode_round_trip) {
  CHECK_EQ(parse_urlencoded("v=" + urlencode("a b&c=d"))["v"], std::string("a b&c=d"));
}

TEST(escapes_html) {
  CHECK_EQ(html_escape("<b>&\"'</b>"), std::string("&lt;b&gt;&amp;&quot;&#39;&lt;/b&gt;"));
}
