#pragma once
#include <string>

// The setup page served by the console. queue_rows_html must already be
// escaped HTML table rows.
std::string render_page(const std::string& token, bool key_set,
                        const std::string& queue_rows_html);

// Entry page: asks for the 4-digit code shown on the TV.
std::string render_code_page(bool wrong_code);
