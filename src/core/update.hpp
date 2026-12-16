#pragma once
#include <string>

#include "core/http.hpp"
#include "core/version.hpp"

struct UpdateCheck {
  enum class Status { NotChecked, UpToDate, Available, ManualRequired, Error };
  Status status = Status::NotChecked;
  Version latest{};
  std::string pkgUrl;
  unsigned long pkgSize = 0;
  std::string error;
};

// Checks https://api.github.com/repos/<repo>/releases/latest and its
// update.json asset. Never throws; failures land in Status::Error.
UpdateCheck check_for_update(const std::string& repo, const Version& current, const HttpGetFn& http);
