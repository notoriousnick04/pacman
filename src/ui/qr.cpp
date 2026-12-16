#include "ui/qr.hpp"

#include "qrcodegen.hpp"

void draw_qr(ImDrawList* dl, const std::string& text, ImVec2 top_left, float size, ImU32 fg,
             ImU32 bg) {
  qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
  const int count = qr.getSize();
  const float module = size / static_cast<float>(count);

  dl->AddRectFilled(top_left, ImVec2(top_left.x + size, top_left.y + size), bg);
  for (int y = 0; y < count; ++y) {
    for (int x = 0; x < count; ++x) {
      if (!qr.getModule(x, y)) continue;
      dl->AddRectFilled(
          ImVec2(top_left.x + x * module, top_left.y + y * module),
          ImVec2(top_left.x + (x + 1) * module, top_left.y + (y + 1) * module), fg);
    }
  }
}
