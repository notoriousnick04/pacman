#include "platform/ps4/ps4_server.hpp"

#include <sys/time.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef PACMAN_HOST
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Sysmodule.h>
#include <orbis/_types/sysmodule.h>
#endif

#include "core/log.hpp"
#include "core/web_form.hpp"
#include "core/web_page.hpp"

namespace {

constexpr size_t kMaxHead = 16 * 1024;
constexpr size_t kMaxBody = 64 * 1024;

// ---- tiny socket layer: SCE network API on the console, libc on the host ----

#ifdef PACMAN_HOST

using SocketId = int;

SocketId sock_open() { return socket(AF_INET, SOCK_STREAM, 0); }
void sock_close(SocketId fd) { close(fd); }
void sock_abort(SocketId fd) { shutdown(fd, SHUT_RDWR); }

int sock_bind_addr(SocketId fd, uint32_t address, uint16_t port) {
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = address;
  addr.sin_port = htons(port);
  return bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
}

int sock_listen(SocketId fd) { return listen(fd, 4); }

SocketId sock_accept(SocketId fd) {
  sockaddr_in addr{};
  socklen_t len = sizeof(addr);
  return accept(fd, reinterpret_cast<sockaddr*>(&addr), &len);
}

int sock_recv(SocketId fd, void* buf, size_t n) {
  return static_cast<int>(recv(fd, buf, n, 0));
}
int sock_send(SocketId fd, const void* buf, size_t n) {
  return static_cast<int>(send(fd, buf, n, 0));
}

void sock_set_reuseaddr(SocketId fd) {
  int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
}

void sock_set_timeouts(SocketId fd, int seconds) {
  timeval tv{seconds, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

uint16_t sock_bound_port(SocketId fd) {
  sockaddr_in addr{};
  socklen_t len = sizeof(addr);
  if (getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return 0;
  return ntohs(addr.sin_port);
}

#else

using SocketId = OrbisNetId;

// FreeBSD socket constants the toolchain headers do not expose.
constexpr int32_t kSolSocket = 0xffff;
constexpr int32_t kSoReuseAddr = 0x0004;
constexpr int32_t kSoSendTimeo = 0x1005;
constexpr int32_t kSoRecvTimeo = 0x1006;

struct Ps4SockaddrIn {
  uint8_t sin_len;
  uint8_t sin_family;
  uint16_t sin_port;
  uint32_t sin_addr;
  uint8_t sin_zero[8];
};

SocketId sock_open() {
  return sceNetSocket("PacmanHttp", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_STREAM, 0);
}
void sock_close(SocketId fd) { sceNetSocketClose(fd); }
void sock_abort(SocketId fd) { sceNetSocketAbort(fd, 0); }

int sock_bind_addr(SocketId fd, uint32_t address, uint16_t port) {
  Ps4SockaddrIn addr{};
  addr.sin_len = sizeof(addr);
  addr.sin_family = ORBIS_NET_AF_INET;
  addr.sin_port = sceNetHtons(port);
  addr.sin_addr = address;
  return sceNetBind(fd, reinterpret_cast<OrbisNetSockaddr*>(&addr), sizeof(addr));
}

int sock_listen(SocketId fd) { return sceNetListen(fd, 4); }

SocketId sock_accept(SocketId fd) {
  Ps4SockaddrIn addr{};
  OrbisNetSocklen_t len = sizeof(addr);
  return sceNetAccept(fd, reinterpret_cast<OrbisNetSockaddr*>(&addr), &len);
}

int sock_recv(SocketId fd, void* buf, size_t n) {
  return static_cast<int>(sceNetRecv(fd, buf, n, 0));
}
int sock_send(SocketId fd, const void* buf, size_t n) {
  return static_cast<int>(sceNetSend(fd, buf, n, 0));
}

void sock_set_reuseaddr(SocketId fd) {
  int yes = 1;
  sceNetSetsockopt(fd, kSolSocket, kSoReuseAddr, &yes, sizeof(yes));
}

void sock_set_timeouts(SocketId fd, int seconds) {
  timeval tv{seconds, 0};
  sceNetSetsockopt(fd, kSolSocket, kSoRecvTimeo, &tv, sizeof(tv));
  sceNetSetsockopt(fd, kSolSocket, kSoSendTimeo, &tv, sizeof(tv));
}

uint16_t sock_bound_port(SocketId fd) {
  Ps4SockaddrIn addr{};
  OrbisNetSocklen_t len = sizeof(addr);
  if (sceNetGetsockname(fd, reinterpret_cast<OrbisNetSockaddr*>(&addr), &len) != 0) return 0;
  const uint16_t p = addr.sin_port;  // network byte order
  return static_cast<uint16_t>((p >> 8) | (p << 8));
}

#endif

// ---- server state ----

std::thread g_server_thread;
std::atomic<bool> g_stop{false};
SocketId g_listen_fd = -1;
uint16_t g_port = 0;
std::string g_token;
std::string g_code;
WebSetupHandlers g_handlers;

void send_all(SocketId fd, const std::string& data) {
  size_t sent = 0;
  while (sent < data.size()) {
    const int n = sock_send(fd, data.data() + sent, data.size() - sent);
    if (n <= 0) return;
    sent += static_cast<size_t>(n);
  }
}

void respond(SocketId fd, int status, const char* reason, const std::string& body,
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

void respond_font(SocketId fd) {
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

void redirect(SocketId fd, const std::string& location) {
  respond(fd, 303, "See Other", "", "Location: " + location + "\r\n");
}

void handle_client(SocketId fd) {
  sock_set_timeouts(fd, 5);

  std::string data;
  char buf[4096];
  size_t head_end = std::string::npos;
  while (head_end == std::string::npos && data.size() < kMaxHead) {
    const int n = sock_recv(fd, buf, sizeof(buf));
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
    content_length = static_cast<size_t>(
        std::strtoul(head.headers["content-length"].c_str(), nullptr, 10));
    if (content_length > kMaxBody) {
      respond(fd, 413, "Payload Too Large", "too large");
      return;
    }
  }
  std::string body = data.substr(head_end + 4);
  while (body.size() < content_length) {
    const int n = sock_recv(fd, buf, sizeof(buf));
    if (n <= 0) {
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
      break;
    }
    body.append(buf, static_cast<size_t>(n));
  }
  body.resize(std::min(body.size(), content_length));

  app_log("web: %s %s", head.method.c_str(), head.path.c_str());

  // The code page: "/" asks for the 4-digit code, "/auth" checks it and
  // redirects to the secret token URL.
  if (head.method == "GET" && (head.path == "/" || head.path == "/index.html")) {
    respond(fd, 200, "OK", render_code_page(false));
    return;
  }
  if (head.method == "POST" && head.path == "/auth") {
    const auto fields = parse_urlencoded(body);
    auto it = fields.find("code");
    if (it != fields.end() && it->second == g_code) {
      redirect(fd, "/" + g_token + "/");
    } else {
      respond(fd, 200, "OK", render_code_page(true));
    }
    return;
  }

  const std::string base = "/" + g_token;
  if (head.path != base && head.path != base + "/" && head.path != base + "/submit-key" &&
      head.path != base + "/submit-links" && head.path != base + "/set-password" &&
      head.path != base + "/pixel.ttf") {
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
    if (head.path == base + "/set-password") {
      auto id = fields.find("id");
      auto pw = fields.find("password");
      if (id != fields.end() && pw != fields.end() && !pw->second.empty() &&
          g_handlers.set_password) {
        g_handlers.set_password(std::atoi(id->second.c_str()), pw->second);
      }
      redirect(fd, base + "/");
      return;
    }
    if (head.path == base + "/submit-links") {
      auto it = fields.find("links");
      if (it != fields.end() && !it->second.empty() && g_handlers.submit_links) {
        auto pw = fields.find("password");
        g_handlers.submit_links(it->second, pw == fields.end() ? "" : pw->second);
      }
      redirect(fd, base + "/");
      return;
    }
  }

  respond(fd, 403, "Forbidden", "forbidden");
}

void serve_loop() {
  while (!g_stop.load()) {
    const SocketId client = sock_accept(g_listen_fd);
    if (client < 0) {
      usleep(50 * 1000);
      continue;
    }
    handle_client(client);
    sock_close(client);
  }
}

}  // namespace

std::string local_ip_address() {
#ifdef PACMAN_HOST
  return "127.0.0.1";
#else
  OrbisNetCtlInfo info{};
  const int32_t init_rv = sceNetCtlInit();
  const int32_t info_rv =
      init_rv == 0 ? sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) : -1;
  if (init_rv == 0 && info_rv == 0 && info.ip_address[0]) return info.ip_address;

  // Fallback: let the routing table name our interface (no NetCtl needed).
  std::string result;
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd >= 0) {
    sockaddr_in remote{};
    remote.sin_family = AF_INET;
    remote.sin_port = htons(53);
    remote.sin_addr.s_addr = htonl(0x08080808);  // 8.8.8.8: no packets sent
    sockaddr_in local{};
    socklen_t len = sizeof(local);
    if (connect(fd, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) == 0 &&
        getsockname(fd, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
      char buf[16] = {};
      if (inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf))) result = buf;
    }
    close(fd);
  }
  return result;
#endif
}

uint16_t web_server_port() { return g_port; }

bool start_web_server(uint16_t preferred_port, const std::string& token,
                      const std::string& code, WebSetupHandlers handlers,
                      std::string& error) {
  if (g_server_thread.joinable()) return true;

  g_token = token;
  g_code = code;
  g_handlers = std::move(handlers);
  g_stop = false;

#ifndef PACMAN_HOST
  // Same prerequisites as working homebrew: the NET module, then the stack.
  app_log("web: load net module = 0x%08X",
          static_cast<unsigned>(sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET)));
  app_log("web: sceNetCtlInit = 0x%08X", static_cast<unsigned>(sceNetCtlInit()));
  app_log("web: sceNetInit = 0x%08X", static_cast<unsigned>(sceNetInit()));
#endif

  // Final candidate 0: let the kernel pick a port from its allowed range.
  const uint16_t candidates[] = {preferred_port, static_cast<uint16_t>(preferred_port + 1),
                                 static_cast<uint16_t>(preferred_port + 2), 9080, 12800, 50000, 0};
  for (const uint16_t port : candidates) {
    g_listen_fd = sock_open();
    if (g_listen_fd < 0) {
      error = "socket failed";
      return false;
    }
    sock_set_reuseaddr(g_listen_fd);

    // The network sandbox refuses INADDR_ANY ("reserved area"); bind our own
    // address, falling back to ANY only if the address is unknown.
    const std::string ip = local_ip_address();
    const uint32_t address = ip.empty() ? 0 : inet_addr(ip.c_str());
    const int bind_rv = sock_bind_addr(g_listen_fd, address, port);
    if (bind_rv != 0) {
      app_log("web: bind failed on port %u: 0x%08X", static_cast<unsigned>(port),
              static_cast<unsigned>(bind_rv));
      sock_close(g_listen_fd);
      g_listen_fd = -1;
      continue;
    }
    if (sock_listen(g_listen_fd) != 0) {
      error = "listen failed";
      sock_close(g_listen_fd);
      g_listen_fd = -1;
      return false;
    }
    g_port = port;
    if (port == 0) {
      // The kernel picked the port; read it back.
      g_port = sock_bound_port(g_listen_fd);
      app_log("web: kernel-assigned port %u", static_cast<unsigned>(g_port));
    }
    break;
  }
  if (g_listen_fd < 0) {
    error = "no free port for the web server";
    return false;
  }

  g_server_thread = std::thread(serve_loop);
  app_log("web: serving on port %u", static_cast<unsigned>(g_port));
  return true;
}

void stop_web_server() {
  g_stop = true;
  if (g_listen_fd >= 0) sock_abort(g_listen_fd);  // unblocks accept
  if (g_server_thread.joinable()) g_server_thread.join();
  if (g_listen_fd >= 0) {
    sock_close(g_listen_fd);
    g_listen_fd = -1;
  }
  app_log("web: stopped");
}
