#include "platform/ps4/ps4_server.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>

#ifndef PACMAN_HOST
#include <orbis/NetCtl.h>
#endif

#include <atomic>
#include <cstring>
#include <thread>

#include "core/log.hpp"
#include "core/web_form.hpp"
#include "core/web_page.hpp"

namespace {

constexpr size_t kMaxHead = 16 * 1024;
constexpr size_t kMaxBody = 64 * 1024;

std::thread g_server_thread;
std::atomic<bool> g_stop{false};
int g_listen_fd = -1;
std::string g_token;
WebSetupHandlers g_handlers;

void send_all(int fd, const std::string& data) {
  size_t sent = 0;
  while (sent < data.size()) {
    const ssize_t n = send(fd, data.data() + sent, data.size() - sent, 0);
    if (n <= 0) return;
    sent += static_cast<size_t>(n);
  }
}

void respond(int fd, int status, const char* reason, const std::string& body,
             const std::string& extra_headers = "") {
  std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
  head += "Content-Type: text/html; charset=utf-8\r\n";
  head += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  head += "Connection: close\r\n";
  head += extra_headers;
  head += "\r\n";
  send_all(fd, head + body);
}

bool read_asset(const char* rel, std::string& out) {
  const char* prefixes[] = {"app0:/", "/app0/", ""};
  for (const char* prefix : prefixes) {
    FILE* f = std::fopen((std::string(prefix) + rel).c_str(), "rb");
    if (!f) continue;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    std::fclose(f);
    return true;
  }
  return false;
}

void respond_font(int fd) {
  std::string font;
  if (!read_asset("assets/fonts/pixel.ttf", font)) {
    respond(fd, 404, "Not Found", "no font");
    return;
  }
  std::string head = "HTTP/1.1 200 OK\r\n";
  head += "Content-Type: font/ttf\r\n";
  head += "Content-Length: " + std::to_string(font.size()) + "\r\n";
  head += "Connection: close\r\n\r\n";
  send_all(fd, head + font);
}

void redirect(int fd, const std::string& location) {
  respond(fd, 303, "See Other", "", "Location: " + location + "\r\n");
}

void handle_client(int fd) {
  // Explicitly blocking with a receive timeout: a silent client (browser
  // preconnect, port scanner) must not wedge the server thread.
  const int flags = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
  timeval tv{5, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  std::string data;
  char buf[4096];
  size_t head_end = std::string::npos;
  while (head_end == std::string::npos && data.size() < kMaxHead) {
    const ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) {
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
      return;
    }
    data.append(buf, static_cast<size_t>(n));
    head_end = data.find("\r\n\r\n");
  }
  if (head_end == std::string::npos) {
    respond(fd, 400, "Bad Request", "bad request");
    return;
  }

  HttpRequestHead head;
  if (!parse_request_head(data.substr(0, head_end + 4), head)) {
    respond(fd, 400, "Bad Request", "bad request");
    return;
  }

  size_t content_length = 0;
  if (head.headers.count("content-length")) {
    content_length = static_cast<size_t>(std::strtoul(head.headers["content-length"].c_str(), nullptr, 10));
    if (content_length > kMaxBody) {
      respond(fd, 413, "Payload Too Large", "too large");
      return;
    }
  }
  std::string body = data.substr(head_end + 4);
  while (body.size() < content_length) {
    const ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) {
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
      break;
    }
    body.append(buf, static_cast<size_t>(n));
  }
  body.resize(std::min(body.size(), content_length));

  app_log("web: %s %s", head.method.c_str(), head.path.c_str());

  const std::string base = "/" + g_token;
  if (head.path != base && head.path != base + "/" && head.path != base + "/submit-key" &&
      head.path != base + "/submit-links" && head.path != base + "/pixel.ttf") {
    respond(fd, 403, "Forbidden", "forbidden");
    return;
  }

  if (head.method == "GET" && head.path == base + "/pixel.ttf") {
    respond_font(fd);
    return;
  }

  if (head.method == "GET" && (head.path == base || head.path == base + "/")) {
    const bool key_set = g_handlers.key_set && g_handlers.key_set();
    const std::string rows = g_handlers.queue_rows_html ? g_handlers.queue_rows_html() : "";
    respond(fd, 200, "OK", render_page(g_token, key_set, rows));
    return;
  }

  if (head.method == "POST") {
    const auto fields = parse_urlencoded(body);
    if (head.path == base + "/submit-key") {
      auto it = fields.find("key");
      if (it != fields.end() && !it->second.empty() && g_handlers.set_key) {
        g_handlers.set_key(it->second);
      }
      redirect(fd, base + "/");
      return;
    }
    if (head.path == base + "/submit-links") {
      auto it = fields.find("links");
      if (it != fields.end() && !it->second.empty() && g_handlers.submit_links) {
        g_handlers.submit_links(it->second);
      }
      redirect(fd, base + "/");
      return;
    }
  }

  respond(fd, 403, "Forbidden", "forbidden");
}

void serve_loop() {
  while (!g_stop.load()) {
    pollfd pfd{g_listen_fd, POLLIN, 0};
    if (poll(&pfd, 1, 250) <= 0) continue;
    const int client = accept(g_listen_fd, nullptr, nullptr);
    if (client < 0) continue;
    handle_client(client);
    close(client);
  }
  if (g_listen_fd >= 0) close(g_listen_fd);
  g_listen_fd = -1;
}

}  // namespace

std::string local_ip_address() {
#ifdef PACMAN_HOST
  return "127.0.0.1";
#else
  OrbisNetCtlInfo info{};
  if (sceNetCtlInit() != 0) return "";
  const int32_t rv = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info);
  if (rv != 0) return "";
  return info.ip_address;
#endif
}

bool start_web_server(uint16_t port, const std::string& token, WebSetupHandlers handlers,
                      std::string& error) {
  if (g_server_thread.joinable()) return true;

  g_token = token;
  g_handlers = std::move(handlers);
  g_stop = false;

  g_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (g_listen_fd < 0) {
    error = "socket failed";
    return false;
  }
  int yes = 1;
  setsockopt(g_listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(port);
  if (bind(g_listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    error = "bind failed on port " + std::to_string(port);
    close(g_listen_fd);
    g_listen_fd = -1;
    return false;
  }
  if (listen(g_listen_fd, 4) != 0) {
    error = "listen failed";
    close(g_listen_fd);
    g_listen_fd = -1;
    return false;
  }
  fcntl(g_listen_fd, F_SETFL, fcntl(g_listen_fd, F_GETFL, 0) | O_NONBLOCK);

  g_server_thread = std::thread(serve_loop);
  app_log("web: serving on port %u", static_cast<unsigned>(port));
  return true;
}

void stop_web_server() {
  g_stop = true;
  if (g_server_thread.joinable()) g_server_thread.join();
  app_log("web: stopped");
}
