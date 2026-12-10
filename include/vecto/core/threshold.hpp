#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <optional>
#include <string_view>
namespace vecto::core {
enum class ThresholdInput { luminance, alpha, red, green, blue, rgb, luminance_rgb };
enum class ThresholdMode { above, below, inside, outside };
enum class ThresholdOutput { colors, mask, alpha };
enum class ThresholdRgbOutput { binary, gate };
enum class ThresholdOrder { rgb, rbg, grb };
template<class T> inline constexpr std::array<std::string_view, 0> threshold_names{};
template<> inline constexpr std::array<std::string_view, 7> threshold_names<ThresholdInput>{"luminance","alpha","red","green","blue","rgb","luminance_rgb"};
template<> inline constexpr std::array<std::string_view, 4> threshold_names<ThresholdMode>{"above","below","inside","outside"};
template<> inline constexpr std::array<std::string_view, 3> threshold_names<ThresholdOutput>{"colors","mask","alpha"};
template<> inline constexpr std::array<std::string_view, 2> threshold_names<ThresholdRgbOutput>{"binary","gate"};
template<> inline constexpr std::array<std::string_view, 3> threshold_names<ThresholdOrder>{"rgb","rbg","grb"};
template<class T> constexpr std::string_view threshold_name(T value) {
 const auto i=static_cast<std::size_t>(value); return i<threshold_names<T>.size()?threshold_names<T>[i]:std::string_view{};
}
template<class T> constexpr std::optional<T> parse_threshold_name(std::string_view name) {
 for(std::size_t i=0;i<threshold_names<T>.size();++i) if(threshold_names<T>[i]==name) return static_cast<T>(i);
 return std::nullopt;
}
inline constexpr std::array<std::string_view,7> threshold_input_labels{"Luminance","Alpha","Red","Green","Blue","RGB Separate","Luminance RGB Split"};
inline constexpr std::array<std::string_view,4> threshold_mode_labels{"Above","Below","Inside Range","Outside Range"};
inline constexpr std::array<std::string_view,3> threshold_output_labels{"Two Colors","Grayscale Mask","Apply to Alpha"};
inline constexpr std::array<std::string_view,2> threshold_rgb_output_labels{"Binary Channels","Gate Original Channels"};
inline constexpr std::array<std::string_view,3> threshold_order_labels{"RGB (Green Center)","RBG (Blue Center)","GRB (Red Center)"};
struct ThresholdSettings final {
 ThresholdInput input{ThresholdInput::luminance_rgb};
 ThresholdMode mode{ThresholdMode::above};
 ThresholdOutput output{ThresholdOutput::colors};
 ThresholdRgbOutput rgb_output{ThresholdRgbOutput::binary};
 ThresholdOrder order{ThresholdOrder::rgb};
 double threshold{.5}, upper{.75}, softness{}, rgb_split{};
 Color low_color{0,0,0,255}, high_color{255,255,255,255};
 friend bool operator==(const ThresholdSettings&,const ThresholdSettings&)=default;
};
struct ThresholdPatch final {
 std::optional<ThresholdInput> input;
 std::optional<ThresholdMode> mode;
 std::optional<ThresholdOutput> output;
 std::optional<ThresholdRgbOutput> rgb_output;
 std::optional<ThresholdOrder> order;
 std::optional<double> threshold, upper, softness, rgb_split;
 std::optional<Color> low_color, high_color;
 friend bool operator==(const ThresholdPatch&,const ThresholdPatch&)=default;
};
void apply_threshold_patch(ThresholdSettings&,const ThresholdPatch&);
bool valid_threshold(const ThresholdSettings&);
} // namespace vecto::core
