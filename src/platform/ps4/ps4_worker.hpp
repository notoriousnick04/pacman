#pragma once
#include <string>

#include "core/download_queue.hpp"
#include "core/http.hpp"

bool start_worker(DownloadQueue& queue, HttpRequestFn request, HttpDownloadFn download,
                  std::string ca_bundle_path, bool insecure);
void stop_worker();  // requests cancel and joins
