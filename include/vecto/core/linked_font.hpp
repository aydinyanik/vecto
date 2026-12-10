#pragma once
#include "vecto/core/text_font_resources.hpp"
#include <string>

namespace vecto::core {
// A family binding is a structural resource identity, not a sampled parameter.
// Accepted bytes are disposable runtime resources retained by undo, never JSON.
struct LinkedFont final {
  std::string family, resolved_family, locator, digest;
  std::string style{"Regular"};
  bool relative_path{true};
  std::shared_ptr<const TextFontResource> resource;
  friend bool operator==(const LinkedFont& a, const LinkedFont& b) {
    return a.family == b.family && a.resolved_family == b.resolved_family &&
        a.locator == b.locator && a.digest == b.digest && a.relative_path == b.relative_path && a.style == b.style;
  }
};
} // namespace vecto::core
