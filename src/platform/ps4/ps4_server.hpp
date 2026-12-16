#pragma once
#include <cstdint>
#include <functional>
#include <string>

struct WebSetupHandlers {
  std::function<void(const std::string& key)> set_key;
  std::function<void(const std::string& links)> submit_links;
  std::function<bool()> key_set;
  std::function<std::string()> queue_rows_html;
};

bool start_web_server(uint16_t port, const std::string& token, WebSetupHandlers handlers,
                      std::string& error);
void stop_web_server();

// The console's LAN address, "" when unavailable.
std::string local_ip_address();
