#include "harness.hpp"
#include "core/web_page.hpp"

TEST(page_has_tokenized_forms) {
  std::string page = render_page("ab12cd34", true, "<tr><td>job</td></tr>");
  CHECK(page.find("action=\"/ab12cd34/submit-key\"") != std::string::npos);
  CHECK(page.find("action=\"/ab12cd34/submit-links\"") != std::string::npos);
  CHECK(page.find("KEY IS SET") != std::string::npos);
  CHECK(page.find("<tr><td>job</td></tr>") != std::string::npos);
}

TEST(page_says_when_key_missing) {
  CHECK(render_page("t", false, "").find("NO KEY SET") != std::string::npos);
}
