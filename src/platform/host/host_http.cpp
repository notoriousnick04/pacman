#include "core/http.hpp"

HttpGetFn make_platform_http(const std::string& /*caBundlePath*/, bool /*insecure*/) {
  return [](const std::string& /*url*/) -> HttpResult {
    HttpResult res;
    res.error = "network not available on host";
    return res;
  };
}
