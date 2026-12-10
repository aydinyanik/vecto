#pragma once

#include <QtCore/QString>

#include <cstddef>
#include <optional>
#include <string>

namespace vecto::ui::windows {

std::optional<std::size_t> utf16_to_utf8_offset(const QString& text, int offset);

int utf8_to_utf16_offset(const std::string& text, std::size_t offset);

}  // namespace vecto::ui::windows
