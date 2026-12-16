#include "core/http.hpp"

#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Ssl.h>

#include <dlfcn.h>

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

#include "core/log.hpp"

namespace {

// A full Mozilla CA bundle does not fit in the SDK's suggested 128 KiB
// pools - sceHttpsLoadCert returns 0x809517D5 (SSL out of memory) - so use
// generous pools with smaller fallbacks (values mirroring known-working
// console homebrew).
constexpr int kNetPoolSize = 4 * 1024 * 1024;
constexpr int kSslPoolSize = 16 * 1024 * 1024;
constexpr int kSslFallbackPoolSize = 8 * 1024 * 1024;
constexpr int kHttpPoolSize = 32 * 1024 * 1024;
constexpr int kHttpFallbackPoolSize = 8 * 1024 * 1024;

constexpr size_t kMaxBody = 1024 * 1024;             // 1 MiB cap for API replies
constexpr uint32_t kTimeoutUsec = 10 * 1000 * 1000;  // 10 s
constexpr const char* kUserAgent = "Pacman/0.1";

// Values of SCE_HTTPS_FLAG_CN_CHECK and SCE_HTTPS_FLAG_VERIFY_ERROR.
constexpr uint32_t kHttpsFlagCnCheck = 0x01;
constexpr uint32_t kHttpsFlagVerifyError = 0x02;

// libSceSsl's certificate holder: {ptr, size}, PEM text.
struct SceHttpsData {
  void* ptr;
  size_t size;
};

bool g_ready = false;
bool g_insecure = false;
int g_sslCtx = -1;
int g_httpCtx = -1;
std::vector<std::vector<char>> g_caData;    // owns the PEM text
std::vector<SceHttpsData> g_caRecords;
std::vector<const SceHttpsData*> g_caList;  // what sceHttpsLoadCert gets

// These exports exist in libSceHttp but the SDK headers declare them
// incompletely, so they are resolved by name through the linked stub
// (RTLD_DEFAULT), which the loader binds to the real system functions.
template <typename Fn>
Fn resolve_http_fn(const char* name) {
  static_assert(sizeof(Fn) > 0, "function pointer type required");
  void* sym = dlsym(RTLD_DEFAULT, name);
  return reinterpret_cast<Fn>(sym);
}

using SetRecvTimeoutFn = int (*)(int32_t, uint32_t);
using SetHeaderMaxSizeFn = int (*)(int32_t, size_t);

SetRecvTimeoutFn recv_timeout_fn() {
  static SetRecvTimeoutFn fn = resolve_http_fn<SetRecvTimeoutFn>("sceHttpSetRecvTimeOut");
  return fn;
}

SetHeaderMaxSizeFn header_max_size_fn() {
  static SetHeaderMaxSizeFn fn =
      resolve_http_fn<SetHeaderMaxSizeFn>("sceHttpSetResponseHeaderMaxSize");
  return fn;
}

std::string hex(int code) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(code));
  return buf;
}

std::string read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void load_ca_bundle(const std::string& pem) {
  const std::string begin = "-----BEGIN CERTIFICATE-----";
  const std::string end = "-----END CERTIFICATE-----";
  size_t pos = 0;
  while (true) {
    size_t b = pem.find(begin, pos);
    if (b == std::string::npos) break;
    size_t e = pem.find(end, b);
    if (e == std::string::npos) break;
    e += end.size();

    // NanoSSL expects the full PEM object with CRLF line endings.
    std::string block = pem.substr(b, e - b);
    std::string crlf;
    crlf.reserve(block.size() + block.size() / 32);
    for (size_t i = 0; i < block.size(); ++i) {
      if (block[i] == '\n') {
        if (i == 0 || block[i - 1] != '\r') crlf += '\r';
        crlf += '\n';
      } else if (block[i] != '\r') {
        crlf += block[i];
      }
    }
    crlf += "\r\n";

    std::vector<char> data(crlf.begin(), crlf.end());
    g_caData.push_back(std::move(data));
    pos = e;
  }
  g_caRecords.reserve(g_caData.size());
  for (auto& block : g_caData) {
    g_caRecords.push_back({block.data(), block.size()});
  }
  g_caList.reserve(g_caRecords.size());
  for (auto& record : g_caRecords) {
    g_caList.push_back(&record);
  }
}

bool ensure_init(const std::string& caBundlePath, bool insecure) {
  if (g_ready) return true;
  g_insecure = insecure;

  const int32_t netctl = sceNetCtlInit();
  app_log("http: sceNetCtlInit %s", hex(netctl).c_str());
  const int32_t net = sceNetInit();
  app_log("http: sceNetInit %s", hex(net).c_str());
  const int32_t netPool = net == 0 ? sceNetPoolCreate("PacmanNet", kNetPoolSize, 0) : -1;
  app_log("http: sceNetPoolCreate %s", hex(netPool).c_str());

  g_sslCtx = sceSslInit(kSslPoolSize);
  if (g_sslCtx < 0) g_sslCtx = sceSslInit(kSslFallbackPoolSize);
  if (g_sslCtx < 0) {
    app_log("http: sceSslInit failed %s", hex(g_sslCtx).c_str());
    return false;
  }

  g_httpCtx = sceHttpInit(netPool, g_sslCtx, kHttpPoolSize);
  if (g_httpCtx < 0) g_httpCtx = sceHttpInit(netPool, g_sslCtx, kHttpFallbackPoolSize);
  if (g_httpCtx < 0) {
    app_log("http: sceHttpInit failed %s", hex(g_httpCtx).c_str());
    return false;
  }

  if (!insecure) {
    const std::string pem = read_file(caBundlePath);
    app_log("http: ca bundle %s (%u bytes)", caBundlePath.c_str(),
            static_cast<unsigned>(pem.size()));
    load_ca_bundle(pem);
    app_log("http: %u ca certs", static_cast<unsigned>(g_caList.size()));
    if (!g_caList.empty()) {
      const int32_t rv = sceHttpsLoadCert(g_httpCtx, static_cast<int32_t>(g_caList.size()),
                                         const_cast<SceHttpsData**>(g_caList.data()), nullptr,
                                         nullptr);
      if (rv != 0) {
        app_log("http: sceHttpsLoadCert failed %s", hex(rv).c_str());
        return false;
      }
    }
  }

  g_ready = true;
  return true;
}

struct Request {
  int tmpl = -1;
  int conn = -1;
  int req = -1;
};

bool open_request(const std::string& url, const std::string& caBundlePath, bool insecure,
                  Request& r, std::string& error) {
  if (!ensure_init(caBundlePath, insecure)) {
    error = "failed to initialize SSL/HTTP";
    return false;
  }

  r.tmpl = sceHttpCreateTemplate(g_httpCtx, kUserAgent, ORBIS_HTTP_VERSION_1_1, 1);
  if (r.tmpl < 0) {
    error = "sceHttpCreateTemplate failed " + hex(r.tmpl);
    return false;
  }
  sceHttpSetConnectTimeOut(r.tmpl, kTimeoutUsec);
  sceHttpSetSendTimeOut(r.tmpl, kTimeoutUsec);
  sceHttpSetResolveTimeOut(r.tmpl, kTimeoutUsec);
  if (SetRecvTimeoutFn set_recv_timeout = recv_timeout_fn()) {
    set_recv_timeout(r.tmpl, kTimeoutUsec);
  }
  if (SetHeaderMaxSizeFn set_header_max = header_max_size_fn()) {
    // GitHub's release download redirect sends ~6.6 KB of headers.
    const int32_t rv = set_header_max(r.tmpl, 32 * 1024);
    app_log("http: response header max size set: %s", hex(rv).c_str());
  } else {
    app_log("http: sceHttpSetResponseHeaderMaxSize not resolved");
  }
  if (insecure) {
    sceHttpsDisableOption(r.tmpl, kHttpsFlagCnCheck | kHttpsFlagVerifyError);
  }

  r.conn = sceHttpCreateConnectionWithURL(r.tmpl, url.c_str(), 1);
  if (r.conn < 0) {
    error = "sceHttpCreateConnectionWithURL failed " + hex(r.conn);
    return false;
  }

  r.req = sceHttpCreateRequestWithURL(r.conn, ORBIS_METHOD_GET, url.c_str(), 0);
  if (r.req < 0) {
    error = "sceHttpCreateRequestWithURL failed " + hex(r.req);
    return false;
  }

  const int32_t rv = sceHttpSendRequest(r.req, nullptr, 0);
  if (rv < 0) {
    error = "sceHttpSendRequest failed " + hex(rv);
    return false;
  }
  return true;
}

void close_request(Request& r) {
  if (r.req >= 0) sceHttpDeleteRequest(r.req);
  if (r.conn >= 0) sceHttpDeleteConnection(r.conn);
  if (r.tmpl >= 0) sceHttpDeleteTemplate(r.tmpl);
  r = Request();
}

}  // namespace

HttpGetFn make_platform_http(const std::string& caBundlePath, bool insecure) {
  return [caBundlePath, insecure](const std::string& url) -> HttpResult {
    HttpResult res;
    Request r;
    if (!open_request(url, caBundlePath, insecure, r, res.error)) {
      close_request(r);
      return res;
    }

    int32_t status = 0;
    if (sceHttpGetStatusCode(r.req, &status) < 0) {
      res.error = "sceHttpGetStatusCode failed";
    } else {
      res.status = status;
      char buf[16 * 1024];
      int n = 0;
      while ((n = sceHttpReadData(r.req, buf, sizeof(buf))) > 0) {
        if (res.body.size() + static_cast<size_t>(n) > kMaxBody) {
          res.error = "response too large";
          break;
        }
        res.body.append(buf, n);
      }
      if (n < 0 && res.error.empty()) res.error = "sceHttpReadData failed " + hex(n);
    }

    close_request(r);
    return res;
  };
}

HttpDownloadFn make_platform_download(const std::string& caBundlePath, bool insecure) {
  return [caBundlePath, insecure](const std::string& url, const std::string& destPath,
                                  const DownloadProgressFn& progress) -> HttpDownloadResult {
    HttpDownloadResult res;
    Request r;
    if (!open_request(url, caBundlePath, insecure, r, res.error)) {
      close_request(r);
      return res;
    }

    FILE* f = std::fopen(destPath.c_str(), "wb");
    if (!f) {
      res.error = "cannot open " + destPath;
      close_request(r);
      return res;
    }

    // Heap buffer: this runs on a worker thread with a small stack.
    std::vector<char> buf(64 * 1024);
    int n = 0;
    unsigned long done = 0;
    while ((n = sceHttpReadData(r.req, buf.data(), static_cast<uint32_t>(buf.size()))) > 0) {
      if (std::fwrite(buf.data(), 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) {
        res.error = "write failed";
        break;
      }
      done += static_cast<unsigned long>(n);
      if (progress) progress(done, 0);
    }
    std::fclose(f);
    if (n < 0 && res.error.empty()) res.error = "sceHttpReadData failed " + hex(n);

    close_request(r);
    res.ok = res.error.empty();
    return res;
  };
}
