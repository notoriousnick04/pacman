#pragma once
#include <string>

// The setup page served by the console. queue_rows_html must already be
// escaped HTML table rows.
std::string render_page(const std::string& token, bool key_set,
                        const std::string& queue_rows_html);
