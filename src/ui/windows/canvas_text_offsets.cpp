#include "canvas_text_offsets.hpp"

namespace vecto::ui::windows {

std::optional<std::size_t> utf16_to_utf8_offset(const QString& text, int offset) {
  if (offset < 0 || offset > text.size()) return std::nullopt;
  if (offset > 0 && offset < text.size() && text[offset - 1].isHighSurrogate() &&
      text[offset].isLowSurrogate()) return std::nullopt;
  return static_cast<std::size_t>(text.left(offset).toUtf8().size());
}

int utf8_to_utf16_offset(const std::string& text, std::size_t offset) {
  if (offset > text.size()) offset = text.size();
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(offset)).size();
}

}  // namespace vecto::ui::windows
