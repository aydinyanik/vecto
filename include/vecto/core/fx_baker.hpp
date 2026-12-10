#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

// FX Baker (docs/features/fx-baker.md): a root-level FX stack item that stores the
// result of everything above it. These settings describe storage, not appearance,
// so they are persisted but never animated; only Enabled is keyable.
namespace vecto::core {
enum class FxBakerFormat : std::uint8_t { lossless, compact };
enum class FxBakerRange : std::uint8_t { playback_range, whole_timeline, current_frame };
inline constexpr std::array<std::string_view, 2> fx_baker_format_names{"lossless", "compact"};
inline constexpr std::array<std::string_view, 2> fx_baker_format_labels{"Lossless", "Compact"};
inline constexpr std::array<std::string_view, 3> fx_baker_range_names{"playback_range", "whole_timeline", "current_frame"};
inline constexpr std::array<std::string_view, 3> fx_baker_range_labels{"Playback Range", "Whole Timeline", "Current Frame"};
struct FxBakerSettings final {
  FxBakerFormat format{FxBakerFormat::lossless};
  FxBakerRange range{FxBakerRange::playback_range};
  bool auto_rebake{};
  friend bool operator==(const FxBakerSettings&, const FxBakerSettings&) = default;
};
struct FxBakerPatch final {
  std::optional<FxBakerFormat> format;
  std::optional<FxBakerRange> range;
  std::optional<bool> auto_rebake;
  friend bool operator==(const FxBakerPatch&, const FxBakerPatch&) = default;
};
[[nodiscard]] std::string_view fx_baker_format_name(FxBakerFormat) noexcept;
[[nodiscard]] std::optional<FxBakerFormat> parse_fx_baker_format(std::string_view) noexcept;
[[nodiscard]] std::string_view fx_baker_range_name(FxBakerRange) noexcept;
[[nodiscard]] std::optional<FxBakerRange> parse_fx_baker_range(std::string_view) noexcept;
void apply_fx_baker_patch(FxBakerSettings&, const FxBakerPatch&);
[[nodiscard]] bool valid_fx_baker(const FxBakerSettings&) noexcept;
} // namespace vecto::core
