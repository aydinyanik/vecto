#pragma once
#include "vecto/core/document_intents.hpp"
#include <optional>
#include <string_view>

namespace vecto::core {
inline std::string_view blend_alignment_name(BlendAlign align) noexcept {
  switch (align) {
    case BlendAlign::page: return "page";
    case BlendAlign::path: return "path";
  }
  return {};
}
inline std::optional<BlendAlign> parse_blend_alignment(std::string_view value) noexcept {
  if (value == "page") return BlendAlign::page;
  if (value == "path") return BlendAlign::path;
  return std::nullopt;
}
} // namespace vecto::core
