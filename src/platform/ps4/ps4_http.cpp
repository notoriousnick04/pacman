#include "core/http.hpp"

#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Ssl.h>

#include <unistd.h>

#include <pthread.h>

#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "core/log.hpp"
#include "core/segments.hpp"

// Declared properly in ps4_http_extra.cpp (the SDK header is incomplete).
int32_t pacman_set_response_header_max_size(int32_t id, size_t size);
int32_t pacman_set_recv_timeout(int32_t id, uint32_t usec);
int32_t pacman_set_auto_redirect(int32_t id, int32_t enable);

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
bool g_single_connection = false;
int g_parallel_connections = 4;
bool g_serialize_setup = false;
int g_sslCtx = -1;
int g_httpCtx = -1;
std::vector<std::vector<char>> g_caData;    // owns the PEM text
std::vector<SceHttpsData> g_caRecords;
std::vector<const SceHttpsData*> g_caList;  // what sceHttpsLoadCert gets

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

bool open_request(const std::string& url, const HttpRequestOptions& opts,
                  const std::string& caBundlePath, bool insecure, Request& r,
                  std::string& error) {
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
  app_log("http: recv timeout %s", hex(pacman_set_recv_timeout(r.tmpl, kTimeoutUsec)).c_str());
  // GitHub's release download redirect sends ~6.6 KB of headers.
  app_log("http: header max size %s",
          hex(pacman_set_response_header_max_size(r.tmpl, 32 * 1024)).c_str());
  // Follow redirects (release downloads redirect to a CDN).
  app_log("http: auto redirect %s", hex(pacman_set_auto_redirect(r.tmpl, 1)).c_str());
  if (insecure) {
    sceHttpsDisableOption(r.tmpl, kHttpsFlagCnCheck | kHttpsFlagVerifyError);
  }

  r.conn = sceHttpCreateConnectionWithURL(r.tmpl, url.c_str(), 1);
  if (r.conn < 0) {
    error = "sceHttpCreateConnectionWithURL failed " + hex(r.conn);
    return false;
  }

  const int32_t method = opts.method == "POST" ? ORBIS_METHOD_POST : ORBIS_METHOD_GET;
  r.req = sceHttpCreateRequestWithURL(r.conn, method, url.c_str(), opts.body.size());
  if (r.req < 0) {
    error = "sceHttpCreateRequestWithURL failed " + hex(r.req);
    return false;
  }
  for (const auto& header : opts.headers) {
    sceHttpAddRequestHeader(r.req, header.first.c_str(), header.second.c_str(), 0);
  }

  const int32_t rv = sceHttpSendRequest(
      r.req, opts.body.empty() ? nullptr : opts.body.data(), opts.body.size());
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

std::string response_headers(int req) {
  char* header = nullptr;
  size_t size = 0;
  if (sceHttpGetAllResponseHeaders(req, &header, &size) != 0 || !header) return "";
  std::string text(header, size);
  // The buffer is deliberately not freed: it comes from the system HTTP
  // library's own heap, and releasing it with our libc corrupted ours.
  return text;
}

// Asks for one byte and reads the total size from Content-Range.
bool probe_range_total(const std::string& url, const std::string& caBundlePath, bool insecure,
                       unsigned long& total) {
  HttpRequestOptions opts;
  opts.headers.push_back({"Range", "bytes=0-0"});
  Request r;
  std::string error;
  if (!open_request(url, opts, caBundlePath, insecure, r, error)) {
    close_request(r);
    return false;
  }
  int32_t status = 0;
  sceHttpGetStatusCode(r.req, &status);
  bool ok = false;
  if (status == 206) {
    const std::string headers = response_headers(r.req);
    const size_t pos = headers.find("ontent-Range:");
    if (pos != std::string::npos) {
      const size_t slash = headers.find('/', pos);
      if (slash != std::string::npos) {
        total = std::strtoul(headers.c_str() + slash + 1, nullptr, 10);
        ok = total > 0;
      }
    }
  }
  close_request(r);
  return ok;
}

// One file over several connections, each writing its own byte range.
struct SegmentContext {
  const std::string* url;
  const std::string* ca_bundle_path;
  bool insecure;
  Segment segment;
  int fd;
  unsigned long total;
  std::atomic<unsigned long>* done;
  std::atomic<bool>* stop;
  std::mutex* progress_mutex;
  const DownloadProgressFn* progress;
  const CancelFn* cancel;
  std::mutex* error_mutex;
  std::string* error;

  void fail(const std::string& message) {
    std::lock_guard<std::mutex> lock(*error_mutex);
    if (error->empty()) *error = message;
    *stop = true;
  }

  static std::mutex& setup_mutex() {
    static std::mutex mutex;
    return mutex;
  }

  void run() {
    HttpRequestOptions opts;
    opts.headers.push_back({"Range", "bytes=" + std::to_string(segment.start) + "-" +
                                         std::to_string(segment.end - 1)});
    Request r;
    std::string open_error;
    {
      // Experiment: some firmware HTTP stacks dislike concurrent setup.
      std::unique_lock<std::mutex> lock(setup_mutex(), std::defer_lock);
      if (g_serialize_setup) lock.lock();
      if (!open_request(*url, opts, *ca_bundle_path, insecure, r, open_error)) {
        close_request(r);
        fail(open_error);
        return;
      }
    }
    int32_t status = 0;
    sceHttpGetStatusCode(r.req, &status);
    if (status != 206) {
      fail("server stopped honoring ranges");
      close_request(r);
      return;
    }

    std::vector<char> buf(64 * 1024);
    unsigned long offset = segment.start;
    int n = 0;
    while ((n = sceHttpReadData(r.req, buf.data(), static_cast<uint32_t>(buf.size()))) > 0) {
      if (*stop || (*cancel && (*cancel)())) {
        *stop = true;
        break;
      }
      if (pwrite(fd, buf.data(), static_cast<size_t>(n), static_cast<off_t>(offset)) != n) {
        fail("write failed");
        break;
      }
      offset += static_cast<unsigned long>(n);
      *done += static_cast<unsigned long>(n);
      if (*progress) {
        std::lock_guard<std::mutex> lock(*progress_mutex);
        (*progress)(done->load(), total);
      }
    }
    if (n < 0) fail("read failed");
    else if (!*stop && offset != segment.end) fail("truncated segment");
    close_request(r);
  }
};

void* segment_thread(void* arg) {
  static_cast<SegmentContext*>(arg)->run();
  return nullptr;
}

HttpDownloadResult parallel_download(const std::string& url, const std::string& destPath,
                                     unsigned long total, const DownloadProgressFn& progress,
                                     const CancelFn& cancel, const std::string& caBundlePath,
                                     bool insecure) {
  HttpDownloadResult res;
  const std::vector<Segment> segments =
      split_segments(total, g_parallel_connections < 1 ? 1 : g_parallel_connections,
                     8 * 1024 * 1024);

  FILE* f = std::fopen(destPath.c_str(), "wb");
  if (!f) {
    res.error = "cannot open " + destPath;
    return res;
  }
  const int fd = fileno(f);

  std::atomic<unsigned long> done{0};
  std::atomic<bool> stop{false};
  std::mutex progress_mutex;
  std::mutex error_mutex;

  std::vector<SegmentContext> contexts;
  contexts.reserve(segments.size());
  for (const Segment& seg : segments) {
    contexts.push_back({&url, &caBundlePath, insecure, seg, fd, total,
                        &done, &stop, &progress_mutex, &progress, &cancel,
                        &error_mutex, &res.error});
  }

  // Full-size stacks: the default thread stack is small and the SCE HTTP
  // call chain is deep - an overflow here lands in the heap, which has no
  // guard page and shows up much later as allocator corruption.
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 1024 * 1024);
  std::vector<pthread_t> threads;
  for (SegmentContext& ctx : contexts) {
    pthread_t thread;
    if (pthread_create(&thread, &attr, segment_thread, &ctx) == 0) {
      threads.push_back(thread);
    } else {
      std::lock_guard<std::mutex> lock(error_mutex);
      if (res.error.empty()) res.error = "could not start a download thread";
      stop = true;
    }
  }
  pthread_attr_destroy(&attr);
  for (pthread_t thread : threads) pthread_join(thread, nullptr);
  std::fclose(f);

  if (stop) {
    if (res.error.empty()) res.error = "cancelled";
  }
  res.ok = res.error.empty();
  return res;
}

}  // namespace

void http_set_single_connection(bool enabled) { g_single_connection = enabled; }
void http_set_parallel_connections(int count) { g_parallel_connections = count; }
void http_set_serialize_setup(bool enabled) { g_serialize_setup = enabled; }

HttpRequestFn make_platform_request(const std::string& caBundlePath, bool insecure) {
  return [caBundlePath, insecure](const std::string& url,
                                  const HttpRequestOptions& opts) -> HttpResult {
    HttpResult res;
    Request r;
    if (!open_request(url, opts, caBundlePath, insecure, r, res.error)) {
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
                                  const DownloadProgressFn& progress,
                                  const CancelFn& cancel) -> HttpDownloadResult {
    HttpDownloadResult res;

    // Resume: append to an existing partial file with a Range request.
    unsigned long offset = 0;
    if (FILE* existing = std::fopen(destPath.c_str(), "rb")) {
      std::fseek(existing, 0, SEEK_END);
      const long size = std::ftell(existing);
      std::fclose(existing);
      if (size > 0) offset = static_cast<unsigned long>(size);
    }

    if (offset == 0 && !g_single_connection) {
      unsigned long total = 0;
      if (probe_range_total(url, caBundlePath, insecure, total) &&
          total > 16ul * 1024 * 1024) {
        app_log("http: parallel download %lu bytes, %d connections", total,
                g_parallel_connections);
        return parallel_download(url, destPath, total, progress, cancel, caBundlePath,
                                 insecure);
      }
    }

    HttpRequestOptions opts;
    if (offset > 0) {
      opts.headers.push_back({"Range", "bytes=" + std::to_string(offset) + "-"});
    }

    Request r;
    if (!open_request(url, opts, caBundlePath, insecure, r, res.error)) {
      close_request(r);
      return res;
    }

    int32_t status = 0;
    if (sceHttpGetStatusCode(r.req, &status) < 0 || status < 200 || status >= 300) {
      res.error = "HTTP " + std::to_string(status);
      close_request(r);
      return res;
    }
    if (offset > 0 && status != 206) {
      res.error = "server does not support resume";
      close_request(r);
      return res;
    }

    size_t expected = 0;
    {
      int32_t length_type = 0;
      size_t length = 0;
      if (sceHttpGetResponseContentLength(r.req, &length_type, &length) == 0 &&
          length_type == 0) {
        expected = length;
      }
    }
    const unsigned long total = offset + static_cast<unsigned long>(expected);

    FILE* f = std::fopen(destPath.c_str(), offset > 0 ? "ab" : "wb");
    if (!f) {
      res.error = "cannot open " + destPath;
      close_request(r);
      return res;
    }

    std::vector<char> buf(64 * 1024);
    int n = 0;
    unsigned long done = 0;
    while ((n = sceHttpReadData(r.req, buf.data(), static_cast<uint32_t>(buf.size()))) > 0) {
      if (cancel && cancel()) {
        res.error = "cancelled";
        break;
      }
      if (std::fwrite(buf.data(), 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) {
        res.error = "write failed";
        break;
      }
      done += static_cast<unsigned long>(n);
      if (progress) progress(offset + done, total);
    }
    std::fclose(f);
    if (n < 0 && res.error.empty()) res.error = "sceHttpReadData failed " + hex(n);
    if (res.error.empty() && expected > 0 && done != expected) res.error = "truncated transfer";
    // The file is left in place on purpose: the caller decides between
    // deleting it (failure) and keeping it (pause/resume).
    close_request(r);
    res.ok = res.error.empty();
    return res;
  };
}
