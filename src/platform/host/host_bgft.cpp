#include "core/bgft.hpp"

void install_prewarm() {}

InstallPkgFn make_platform_install_pkg() {
  return [](const std::string& /*pkgPath*/) -> BgftResult {
    return {false, 0, "install service not available on host"};
  };
}
