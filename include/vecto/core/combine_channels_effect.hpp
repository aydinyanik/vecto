#pragma once
// Combine Channels (docs/features/procedural-materials.md, section 4.1): an image node that packs
// one channel of each of up to four images into the red, green, blue and alpha channels of one
// image, the inverse of reading one channel of an image (packed maps such as AO / Roughness /
// Metallic). Inputs Red, Green, Blue and Alpha each give the channel its source setting picks.
// A Data input is one number and gives it whatever the setting picks; a Color input gives its
// encoded (what you see) channel or luminance, and its coverage for Alpha. The result is a Color
// image whose encoded channels are those numbers, opaque while Alpha is unconnected, across the
// union of its inputs' frames (section 4.4). Graph-only like Merge: never in a stack.

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace vecto::core {

// Which channel of its input an output channel takes.
enum class CombineChannelsSource { red, green, blue, alpha, luminance };

template <class T> inline constexpr auto combine_channels_enum_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto combine_channels_enum_names<CombineChannelsSource> =
    std::array<std::string_view, 5>{"red", "green", "blue", "alpha", "luminance"};
inline constexpr std::array<std::string_view, 5> kCombineChannelsSourceLabels{"Red", "Green", "Blue", "Alpha",
                                                                              "Luminance"};

template <class T> constexpr std::string_view combine_channels_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < combine_channels_enum_names<T>.size() ? combine_channels_enum_names<T>[index] : "";
}
template <class T> constexpr std::optional<T> parse_combine_channels_enum(std::string_view text) {
  for (std::size_t i = 0; i < combine_channels_enum_names<T>.size(); ++i)
    if (combine_channels_enum_names<T>[i] == text) return static_cast<T>(i);
  return std::nullopt;
}

struct CombineChannelsSettings final {
#define COMBINE_CHANNELS_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "combine_channels_fields.inc"
#undef COMBINE_CHANNELS_FIELD
  friend bool operator==(const CombineChannelsSettings&, const CombineChannelsSettings&) = default;
};

struct CombineChannelsPatch final {
#define COMBINE_CHANNELS_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "combine_channels_fields.inc"
#undef COMBINE_CHANNELS_FIELD
  friend bool operator==(const CombineChannelsPatch&, const CombineChannelsPatch&) = default;
};

inline void apply_combine_channels_patch(CombineChannelsSettings& value, const CombineChannelsPatch& patch) {
#define COMBINE_CHANNELS_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "combine_channels_fields.inc"
#undef COMBINE_CHANNELS_FIELD
}

[[nodiscard]] inline bool valid_combine_channels(const CombineChannelsSettings& value) noexcept {
#define COMBINE_CHANNELS_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (combine_channels_enum_name(value.MEMBER).empty()) return false;
#include "combine_channels_fields.inc"
#undef COMBINE_CHANNELS_FIELD
  return true;
}

// The node's image inputs: Red is its primary input, Green, Blue and Alpha its side inputs
// (fx_graph_side_inputs), then the Mask input.
inline constexpr std::size_t kCombineChannelsInputs = 4;

}  // namespace vecto::core
