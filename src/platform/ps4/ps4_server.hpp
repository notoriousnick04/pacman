#pragma once
#include <cstdint>
#include <functional>
#include <string>

struct WebSetupHandlers {
  std::function<void(const std::string& key)> set_key;
  std::function<void(const std::string& links, const std::string& password)> submit_links;
  std::function<void(int job_id, const std::string& password)> set_password;
  std::function<bool()> key_set;
  std::function<std::string()> queue_rows_html;
};

// Tries preferred_port, then a few nearby ports if it is taken.
bool start_web_server(uint16_t preferred_port, const std::string& token,
                      const std::string& code, WebSetupHandlers handlers, std::string& error);
void stop_web_server();

// The port actually bound (valid after a successful start).
uint16_t web_server_port();

// The console's LAN address, "" when unavailable.
std::string local_ip_address();
