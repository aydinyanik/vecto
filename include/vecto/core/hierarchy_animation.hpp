#pragma once

#include <array>
#include <string>

namespace vecto::core {
enum class HierarchyAnimationMode {
  preserve_current, keep_local, move_to_parent, preserve_world
};
struct HierarchyAnimationChoices {
  bool affected{};
  // Empty means eligible. Reasons are shown on disabled menu actions.
  std::array<std::string, 4> disabled_reason;
};
} // namespace vecto::core
