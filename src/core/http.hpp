#pragma once
#include <functional>
#include <string>

struct HttpResult {
  long status = 0;
  std::string body;
  std::string error;
  bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

using HttpGetFn = std::function<HttpResult(const std::string& url)>;

// caBundlePath: PEM file with CA roots. insecure: skip certificate checks.
HttpGetFn make_platform_http(const std::string& caBundlePath, bool insecure);
