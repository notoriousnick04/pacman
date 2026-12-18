#include "harness.hpp"
#include "core/torbox.hpp"

static const char* kCreateOk = R"({"success":true,"error":null,"detail":"","data":{"webdownload_id":77}})";
static const char* kMylistOk = R"({"success":true,"error":null,"data":[
  {"id":76,"name":"other","download_state":"downloading","files":[]},
  {"id":77,"name":"pacman.pkg","download_state":"completed","files":[
    {"id":5,"name":"pacman.pkg","size":100},{"id":6,"name":"dlc.pkg","size":50}]}]})";
static const char* kRequestdlOk = R"({"success":true,"error":null,"data":"https://cdn.torbox.app/x?token=1"})";

TEST(parses_create_id) {
  long id = 0; std::string err;
  CHECK(torbox_parse_create(kCreateOk, id, err));
  CHECK_EQ(id, 77L);
}

TEST(create_error_message) {
  long id = 0; std::string err;
  CHECK(!torbox_parse_create(R"({"success":false,"error":"BAD_TOKEN","detail":"bad key"})", id, err));
  CHECK(err.find("bad key") != std::string::npos);
}

TEST(parses_mylist_item_and_files) {
  TorBoxList list; std::string err;
  CHECK(torbox_parse_mylist(kMylistOk, 77, list, err));
  CHECK_EQ(list.files.size(), size_t(2));
  CHECK_EQ(list.files[1].name, std::string("dlc.pkg"));
  CHECK_EQ(list.total_size, 150ul);
  CHECK(torbox_files_ready(list));
}

TEST(list_not_ready_while_downloading) {
  TorBoxList list; std::string err;
  CHECK(torbox_parse_mylist(R"({"success":true,"data":[{"id":77,"download_state":"downloading","files":[]}]})", 77, list, err));
  CHECK(!torbox_files_ready(list));
}

TEST(parses_requestdl_url) {
  std::string url, err;
  CHECK(torbox_parse_requestdl(kRequestdlOk, url, err));
  CHECK_EQ(url, std::string("https://cdn.torbox.app/x?token=1"));
}

TEST(create_body_includes_password) {
  CHECK_EQ(torbox_create_body("https://x/a b", "p@ss word"),
           std::string("link=https%3A%2F%2Fx%2Fa+b&password=p%40ss+word"));
  CHECK_EQ(torbox_create_body("https://x/a"), std::string("link=https%3A%2F%2Fx%2Fa"));
}
