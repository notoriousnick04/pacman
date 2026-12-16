#include "core/web_page.hpp"

#include <sstream>

std::string render_page(const std::string& token, bool key_set,
                        const std::string& queue_rows_html) {
  std::ostringstream page;
  page << "<!DOCTYPE html>\n"
       << "<html><head><meta charset=\"utf-8\">"
       << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
       << "<title>Pacman</title>\n"
       << "<style>\n"
       << "body{background:#101226;color:#f0ecdc;font-family:monospace;margin:0;padding:24px}\n"
       << "h1{color:#ffd23f;font-size:20px;letter-spacing:2px}\n"
       << "h2{color:#8c92b4;font-size:13px;margin-top:32px;letter-spacing:1px}\n"
       << "form{margin:14px 0}\n"
       << "input,textarea{background:#181c38;color:#f0ecdc;border:2px solid #e8e4d0;"
          "padding:10px;width:100%;box-sizing:border-box;font-family:monospace;font-size:15px}\n"
       << "textarea{height:110px}\n"
       << "button{background:#ffd23f;color:#101226;border:0;padding:12px 26px;margin-top:10px;"
          "font-family:monospace;font-weight:bold;font-size:15px;cursor:pointer}\n"
       << "table{border-collapse:collapse;width:100%;font-size:13px}\n"
       << "td,th{border-bottom:1px solid #2c3158;padding:6px;text-align:left}\n"
       << ".state{color:#8c92b4}\n"
       << ".ok{color:#7dd87d}.err{color:#ff6b6b}\n"
       << ".hint{color:#8c92b4;font-size:12px;margin-top:6px}\n"
       << "</style></head><body>\n"
       << "<h1>&#9679; PACMAN &mdash; SETUP</h1>\n"
       << "<h2>TORBOX API KEY</h2>\n"
       << "<div class=\"state\">" << (key_set ? "KEY IS SET" : "NO KEY SET") << "</div>\n"
       << "<form method=\"post\" action=\"/" << token << "/submit-key\">"
       << "<input name=\"key\" placeholder=\"paste your TorBox API key\">"
       << "<button type=\"submit\">SAVE KEY</button></form>\n"
       << "<div class=\"hint\">Saved on the console. Leave empty to keep the current key.</div>\n"
       << "<h2>LINKS (ONE PER LINE)</h2>\n"
       << "<form method=\"post\" action=\"/" << token << "/submit-links\">"
       << "<textarea name=\"links\" placeholder=\"https://.../file.pkg\"></textarea>"
       << "<button type=\"submit\">DOWNLOAD</button></form>\n"
       << "<div class=\"hint\">.pkg files land in /data/pkg and are install-ready "
          "(Debug Settings &gt; Package Installer).</div>\n"
       << "<h2>QUEUE</h2>\n"
       << "<table><tr><th>FILE</th><th>STATE</th><th>SIZE</th></tr>" << queue_rows_html
       << "</table>\n"
       << "</body></html>\n";
  return page.str();
}
