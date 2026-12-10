#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// NaN Cleanup (live-effects.md): repairs pixels a render engine wrote as NaN or Inf.
// Neighbors fills each defect from the surrounding valid pixels, Frames takes the same
// pixel from the previous or next frame (Neighbors where both are defective too), and
// Color replaces defects with one color.
enum class NanCleanupMethod { neighbors, frames, color };
inline constexpr std::array<std::string_view, 3> nan_cleanup_method_names{"neighbors", "frames", "color"};
inline constexpr std::array<std::string_view, 3> nan_cleanup_method_labels{
    "Neighbors", "Previous/Next Frame", "Color"};
std::string_view nan_cleanup_method_name(NanCleanupMethod) noexcept;
std::optional<NanCleanupMethod> parse_nan_cleanup_method(std::string_view) noexcept;

struct NanCleanupSettings final {
  NanCleanupMethod method{NanCleanupMethod::neighbors};
  Color color{0.0, 0.0, 0.0, 1.0};
  // Shows the defects magenta in interactive views; never in final renders.
  bool highlight{};
  friend bool operator==(const NanCleanupSettings&, const NanCleanupSettings&) = default;
};

struct NanCleanupPatch final {
  std::optional<NanCleanupMethod> method{};
  std::optional<Color> color{};
  std::optional<bool> highlight{};
  friend bool operator==(const NanCleanupPatch&, const NanCleanupPatch&) = default;
};

void apply_nan_cleanup_patch(NanCleanupSettings&, const NanCleanupPatch&);
bool valid_nan_cleanup(const NanCleanupSettings&) noexcept;
} // namespace vecto::core
