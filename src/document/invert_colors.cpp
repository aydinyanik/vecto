#include "vecto/core/invert_colors.hpp"

#include <cmath>

namespace vecto::core {

std::string_view invert_colors_channels_name(InvertColorsChannels value) noexcept {
  switch (value) {
    case InvertColorsChannels::together: return "together";
    case InvertColorsChannels::per_channel: return "per_channel";
  }
  return {};
}

std::optional<InvertColorsChannels> parse_invert_colors_channels(std::string_view value) noexcept {
  if (value == "together") return InvertColorsChannels::together;
  if (value == "per_channel") return InvertColorsChannels::per_channel;
  return std::nullopt;
}

void apply_invert_colors_patch(InvertColorsSettings& value, const InvertColorsPatch& patch) noexcept {
  if (patch.channels) value.channels = *patch.channels;
  if (patch.amount) value.amount = *patch.amount;
  if (patch.red) value.red = *patch.red;
  if (patch.green) value.green = *patch.green;
  if (patch.blue) value.blue = *patch.blue;
  if (patch.alpha) value.alpha = *patch.alpha;
}

bool valid_invert_colors(const InvertColorsSettings& value) noexcept {
  if (invert_colors_channels_name(value.channels).empty()) return false;
  for (const double amount : {value.amount, value.red, value.green, value.blue, value.alpha})
    if (!std::isfinite(amount) || amount < 0.0 || amount > 1.0) return false;
  return true;
}

} // namespace vecto::core
