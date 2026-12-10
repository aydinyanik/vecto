#pragma once
// What the active canvas tool does with each mouse button, modifier and key, for the
// status strip's key hints.
#include "status_hints.hpp"

namespace vecto::ui::windows { class ProductCanvas; }

namespace vecto_desktop {

struct ToolHints {
  QString tool;
  std::vector<StatusHint> hints;
};

[[nodiscard]] ToolHints active_tool_hints(const vecto::ui::windows::ProductCanvas& canvas);

}  // namespace vecto_desktop
