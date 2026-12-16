#include "core/bgft.hpp"

InstallPkgFn make_platform_install_pkg() {
  return [](const std::string& /*pkgPath*/) -> BgftResult {
    return {false, 0, "install service not available on host"};
  };
}
