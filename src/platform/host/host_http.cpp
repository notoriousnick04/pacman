#include "core/http.hpp"

HttpGetFn make_platform_http(const std::string& /*caBundlePath*/, bool /*insecure*/) {
  return [](const std::string& /*url*/) -> HttpResult {
    HttpResult res;
    res.error = "network not available on host";
    return res;
  };
}

HttpRequestFn make_platform_request(const std::string& /*caBundlePath*/, bool /*insecure*/) {
  return [](const std::string& /*url*/, const HttpRequestOptions& /*options*/) -> HttpResult {
    HttpResult res;
    res.error = "network not available on host";
    return res;
  };
}

HttpDownloadFn make_platform_download(const std::string& /*caBundlePath*/,
                                      bool /*insecure*/) {
  return [](const std::string& /*url*/, const std::string& /*destPath*/,
            const DownloadProgressFn& /*progress*/,
            const CancelFn& /*cancel*/) -> HttpDownloadResult {
    HttpDownloadResult res;
    res.error = "network not available on host";
    return res;
  };
}
