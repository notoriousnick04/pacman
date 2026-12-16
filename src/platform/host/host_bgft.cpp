#include "core/bgft.hpp"

BgftInstallFn make_platform_bgft() {
  return [](const std::string& /*pkgUrl*/, unsigned long /*pkgSize*/) -> BgftResult {
    return {false, 0, "BGFT not available on host"};
  };
}
