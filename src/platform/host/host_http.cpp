#include "core/http.hpp"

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

void http_set_single_connection(bool /*enabled*/) {}
void http_set_parallel_connections(int /*count*/) {}
void http_set_serialize_setup(bool /*enabled*/) {}
