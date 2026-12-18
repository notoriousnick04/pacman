// Host preview of the web setup server: runs the console's server code on the
// development machine so the page flow can be exercised without a PS4.
// Build with -DPACMAN_HOST (make preview).
#include <cstdio>
#include <string>
#include <vector>

#include "core/download_queue.hpp"
#include "core/web_form.hpp"
#include "platform/ps4/ps4_server.hpp"

int main() {
  DownloadQueue queue("/tmp/pacman-preview/pkg", "/tmp/pacman-preview/downloads");
  queue.prepare_directories();
  queue.submit("https://example.com/pacman-v1.pkg", "");
  queue.submit("https://example.com/movie.mp4", "");

  WebSetupHandlers handlers;
  handlers.set_key = [](const std::string& key) {
    std::printf("preview: key submitted: %s\n", key.c_str());
  };
  handlers.submit_links = [&queue](const std::string& links, const std::string& password) {
    std::printf("preview: links submitted (password %s):\n%s\n",
                password.empty() ? "none" : "set", links.c_str());
    size_t pos = 0;
    while (pos < links.size()) {
      const size_t eol = links.find('\n', pos);
      const std::string line =
          links.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
      if (!line.empty()) queue.submit(line, "");
      if (eol == std::string::npos) break;
      pos = eol + 1;
    }
  };
  handlers.key_set = [] { return true; };
  handlers.queue_rows_html = [&queue] {
    std::string rows;
    for (const DownloadJob& job : queue.snapshot()) {
      rows += "<tr><td>" + html_escape(job.display_name) + "</td><td class=\"state\">" +
              job_state_name(job.state) + "</td><td>" + std::to_string(job.total_bytes) +
              "</td></tr>";
    }
    return rows;
  };

  std::string error;
  if (!start_web_server(8080, "testtoken", "1234", handlers, error)) {
    std::printf("preview: server failed: %s\n", error.c_str());
    return 1;
  }
  std::printf("preview: http://127.0.0.1:8080/ code 1234 (type q + enter to stop)\n");

  char line[256];
  while (std::fgets(line, sizeof(line), stdin)) {
    if (line[0] == 'q') break;
  }
  stop_web_server();
  return 0;
}
