#include "core/http.hpp"

#include <orbis/Http.h>
#include <orbis/Ssl.h>

#include <dlfcn.h>

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace {

// Pool sizes suggested by the SDK's _types/http.h.
constexpr int kSslPoolSize = SSL_POOLSIZE;
constexpr int kHttpPoolSize = LIBHTTP_POOLSIZE;

constexpr size_t kMaxBody = 1024 * 1024;         // 1 MiB cap
constexpr uint32_t kTimeoutUsec = 10 * 1000 * 1000;  // 10 s
constexpr const char* kUserAgent = "Pacman/0.1";

// Values of SCE_HTTPS_FLAG_CN_CHECK and SCE_HTTPS_FLAG_VERIFY_ERROR.
constexpr uint32_t kHttpsFlagCnCheck = 0x01;
constexpr uint32_t kHttpsFlagVerifyError = 0x02;

struct CaCertEntry {
  void* cert;
  uint32_t len;
};

bool g_ready = false;
bool g_insecure = false;
int g_sslCtx = -1;
int g_httpCtx = -1;
std::vector<std::vector<char>> g_caData;  // owns the PEM blocks
std::vector<CaCertEntry> g_caList;

using SetRecvTimeoutFn = int (*)(int32_t, uint32_t);

// The SDK header declares this without its real parameters; resolve the export.
SetRecvTimeoutFn recv_timeout_fn() {
  static SetRecvTimeoutFn fn = []() -> SetRecvTimeoutFn {
    void* lib = dlopen("/system/common/lib/libSceHttp.sprx", RTLD_LAZY);
    if (!lib) return nullptr;
    return reinterpret_cast<SetRecvTimeoutFn>(dlsym(lib, "sceHttpSetRecvTimeOut"));
  }();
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
    std::vector<char> block(pem.begin() + b, pem.begin() + e);
    block.push_back('\0');
    g_caData.push_back(std::move(block));
    pos = e;
  }
  g_caList.reserve(g_caData.size());
  for (auto& block : g_caData) {
    g_caList.push_back({block.data(), static_cast<uint32_t>(block.size())});
  }
}

bool ensure_init(const std::string& caBundlePath, bool insecure) {
  if (g_ready) return true;
  g_insecure = insecure;

  g_sslCtx = sceSslInit(kSslPoolSize);
  if (g_sslCtx < 0) return false;

  g_httpCtx = sceHttpInit(0, g_sslCtx, kHttpPoolSize);
  if (g_httpCtx < 0) return false;

  if (!insecure) {
    load_ca_bundle(read_file(caBundlePath));
    if (!g_caList.empty() &&
        sceHttpsLoadCert(g_httpCtx, static_cast<int32_t>(g_caList.size()),
                         g_caList.data(), nullptr, nullptr) != 0) {
      return false;
    }
  }

  g_ready = true;
  return true;
}

}  // namespace

HttpGetFn make_platform_http(const std::string& caBundlePath, bool insecure) {
  return [caBundlePath, insecure](const std::string& url) -> HttpResult {
    HttpResult res;
    if (!ensure_init(caBundlePath, insecure)) {
      res.error = "failed to initialize SSL/HTTP";
      return res;
    }

    int tmpl = sceHttpCreateTemplate(g_httpCtx, kUserAgent, ORBIS_HTTP_VERSION_1_1, 1);
    if (tmpl < 0) {
      res.error = "sceHttpCreateTemplate failed " + hex(tmpl);
      return res;
    }
    sceHttpSetConnectTimeOut(tmpl, kTimeoutUsec);
    sceHttpSetSendTimeOut(tmpl, kTimeoutUsec);
    sceHttpSetResolveTimeOut(tmpl, kTimeoutUsec);
    if (SetRecvTimeoutFn set_recv_timeout = recv_timeout_fn()) {
      set_recv_timeout(tmpl, kTimeoutUsec);
    }
    if (insecure) {
      sceHttpsDisableOption(tmpl, kHttpsFlagCnCheck | kHttpsFlagVerifyError);
    }

    int conn = sceHttpCreateConnectionWithURL(tmpl, url.c_str(), 1);
    if (conn < 0) {
      res.error = "sceHttpCreateConnectionWithURL failed " + hex(conn);
      sceHttpDeleteTemplate(tmpl);
      return res;
    }

    int req = sceHttpCreateRequestWithURL(conn, ORBIS_METHOD_GET, url.c_str(), 0);
    if (req < 0) {
      res.error = "sceHttpCreateRequestWithURL failed " + hex(req);
      sceHttpDeleteConnection(conn);
      sceHttpDeleteTemplate(tmpl);
      return res;
    }

    int rv = sceHttpSendRequest(req, nullptr, 0);
    if (rv < 0) {
      res.error = "sceHttpSendRequest failed " + hex(rv);
    } else {
      int32_t status = 0;
      if (sceHttpGetStatusCode(req, &status) < 0) {
        res.error = "sceHttpGetStatusCode failed";
      } else {
        res.status = status;
        char buf[16 * 1024];
        int n = 0;
        while ((n = sceHttpReadData(req, buf, sizeof(buf))) > 0) {
          if (res.body.size() + static_cast<size_t>(n) > kMaxBody) {
            res.error = "response too large";
            break;
          }
          res.body.append(buf, n);
        }
        if (n < 0 && res.error.empty()) res.error = "sceHttpReadData failed " + hex(n);
      }
    }

    sceHttpDeleteRequest(req);
    sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tmpl);
    return res;
  };
}
