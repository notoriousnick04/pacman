#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

struct HttpResult {
  long status = 0;
  std::string body;
  std::string error;
  bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

struct HttpRequestOptions {
  std::string method = "GET";
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

using HttpRequestFn =
    std::function<HttpResult(const std::string& url, const HttpRequestOptions& options)>;

// Reports bytes written so far (total may be 0 when the server does not say).
using DownloadProgressFn = std::function<void(unsigned long done, unsigned long total)>;

struct HttpDownloadResult {
  bool ok = false;
  std::string error;
};

// Returns true when the transfer should be abandoned.
using CancelFn = std::function<bool()>;

using HttpDownloadFn =
    std::function<HttpDownloadResult(const std::string& url, const std::string& destPath,
                                    const DownloadProgressFn& progress,
                                    const CancelFn& cancel)>;

// caBundlePath: PEM file with CA roots. insecure: skip certificate checks.
HttpRequestFn make_platform_request(const std::string& caBundlePath, bool insecure);
HttpDownloadFn make_platform_download(const std::string& caBundlePath, bool insecure);

// Diagnostic: force one connection even when the server supports ranges.
void http_set_single_connection(bool enabled);
void http_set_parallel_connections(int count);
void http_set_serialize_setup(bool enabled);
