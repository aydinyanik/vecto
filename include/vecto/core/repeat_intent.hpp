#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// Repeat runs its direct leaf modifiers as one chain per iteration. From Source feeds
// every iteration the source children; Accumulate feeds the previous iteration's result.
enum class RepeatMode : std::uint8_t { from_source, accumulate };
enum class RepeatOutput : std::uint8_t { all, last };
// Last Behind draws later iterations below earlier ones (and the source on top).
enum class RepeatDrawOrder : std::uint8_t { last_behind, last_on_top };
inline constexpr std::array<std::string_view, 2> kRepeatModes{"from-source", "accumulate"};
inline constexpr std::array<std::string_view, 2> kRepeatOutputs{"all", "last"};
inline constexpr std::array<std::string_view, 2> kRepeatDrawOrders{"last-behind", "last-on-top"};
inline constexpr std::uint32_t kMaximumRepeatIterations = 64;
// A Switch node's Index (it wraps over the connected inputs, so large values stay valid).
inline constexpr std::uint32_t kMaximumFxSwitchIndex = 9999;

template<class Enum, std::size_t N>
std::optional<Enum> repeat_choice(std::string_view name, const std::array<std::string_view, N>& names) {
  const auto found = std::ranges::find(names, name);
  return found == names.end() ? std::nullopt : std::optional{static_cast<Enum>(found - names.begin())};
}
template<std::size_t N>
std::string_view repeat_choice_name(std::uint8_t value, const std::array<std::string_view, N>& names) {
  return value < N ? names[value] : std::string_view{};
}
inline std::string_view repeat_mode_name(RepeatMode v) { return repeat_choice_name(std::uint8_t(v), kRepeatModes); }
inline std::string_view repeat_output_name(RepeatOutput v) { return repeat_choice_name(std::uint8_t(v), kRepeatOutputs); }
inline std::string_view repeat_draw_order_name(RepeatDrawOrder v) {
  return repeat_choice_name(std::uint8_t(v), kRepeatDrawOrders);
}
inline auto parse_repeat_mode(std::string_view v) { return repeat_choice<RepeatMode>(v, kRepeatModes); }
inline auto parse_repeat_output(std::string_view v) { return repeat_choice<RepeatOutput>(v, kRepeatOutputs); }
inline auto parse_repeat_draw_order(std::string_view v) { return repeat_choice<RepeatDrawOrder>(v, kRepeatDrawOrders); }

struct RepeatIntent final {
  std::uint32_t iterations{5};
  RepeatMode mode{RepeatMode::accumulate};
  RepeatOutput output{RepeatOutput::all};
  bool include_source{};
  RepeatDrawOrder draw_order{RepeatDrawOrder::last_behind};
  friend bool operator==(const RepeatIntent&, const RepeatIntent&) = default;
};
// A partial Repeat edit (FX Groups store a RepeatIntent per group).
struct RepeatPatch final {
  std::optional<std::uint32_t> iterations{};
  std::optional<RepeatMode> mode{};
  std::optional<RepeatOutput> output{};
  std::optional<bool> include_source{};
  std::optional<RepeatDrawOrder> draw_order{};
  friend bool operator==(const RepeatPatch&, const RepeatPatch&) = default;
};
inline void apply_repeat_patch(RepeatIntent& value, const RepeatPatch& patch) noexcept {
  if (patch.iterations) value.iterations = *patch.iterations;
  if (patch.mode) value.mode = *patch.mode;
  if (patch.output) value.output = *patch.output;
  if (patch.include_source) value.include_source = *patch.include_source;
  if (patch.draw_order) value.draw_order = *patch.draw_order;
}
inline bool valid_repeat_intent(const RepeatIntent& value) noexcept {
  return value.iterations >= 1 && value.iterations <= kMaximumRepeatIterations &&
         !repeat_mode_name(value.mode).empty() && !repeat_output_name(value.output).empty() &&
         !repeat_draw_order_name(value.draw_order).empty();
}
}  // namespace vecto::core
