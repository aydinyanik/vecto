#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {
enum class KeyerScreen { automatic, green, blue, red };
enum class KeyerView { final, matte, pre_matte, status, tuning, intermediate, spill };
enum class KeyerSpill { none, rare, medium, strong, extreme };
enum class KeyerAlpha { multiply, ignore, add, subtract };
enum class KeyerReplace { none, source, hard_color, soft_color };
template<class T> inline constexpr auto keyer_enum_names = std::array<std::string_view,0>{};
template<> inline constexpr auto keyer_enum_names<KeyerScreen> =
    std::array<std::string_view,4>{"automatic","green","blue","red"};
template<> inline constexpr auto keyer_enum_names<KeyerView> =
    std::array<std::string_view,7>{"final","matte","pre_matte","status","tuning","intermediate","spill"};
template<> inline constexpr auto keyer_enum_names<KeyerSpill> =
    std::array<std::string_view,5>{"none","rare","medium","strong","extreme"};
template<> inline constexpr auto keyer_enum_names<KeyerAlpha> =
    std::array<std::string_view,4>{"multiply","ignore","add","subtract"};
template<> inline constexpr auto keyer_enum_names<KeyerReplace> =
    std::array<std::string_view,4>{"none","source","hard_color","soft_color"};
template<class T> constexpr std::string_view keyer_enum_name(T value) {
  const auto index=static_cast<std::size_t>(value);
  return index<keyer_enum_names<T>.size()?keyer_enum_names<T>[index]:std::string_view{};
}
template<class T> constexpr std::optional<T> parse_keyer_enum(std::string_view name) {
  for (std::size_t i=0;i<keyer_enum_names<T>.size();++i)
    if (keyer_enum_names<T>[i]==name) return static_cast<T>(i);
  return std::nullopt;
}
// RGB key/unmix operations use straight linear-sRGB. Matte radii are in FX-owner
// document units; all mattes are bounded scalar data. Swatch alpha is picker state.
struct DeltaKeyerSettings final {
  KeyerScreen screen{KeyerScreen::automatic}; KeyerView view{KeyerView::final};
  KeyerSpill spill{KeyerSpill::medium}; KeyerAlpha source_alpha{KeyerAlpha::multiply};
  KeyerReplace replace{KeyerReplace::none};
  Color screen_color{0,255,0,255}, key_reference{255,255,255,255},
      spill_reference{255,255,255,255}, edge_color{128,128,128,255};
  bool pre_matte{}, lock_balance{true}, lock_tuning{true}, invert_solid{}, invert_garbage{};
  bool solid_luminance{}, garbage_luminance{};
  double gain{1}, balance{.5}, pre_blur{}, clean_plate_mix{1};
  double pre_threshold{.1}, pre_softness{.05}, pre_erode{}, pre_blur_radius{};
  double black_clip{}, white_clip{1}, matte_gamma{1}, erode_dilate{}, matte_blur{};
  double clean_foreground{}, clean_background{}, restore_fringe{};
  double spill_strength{1}, spill_balance{.5}, spill_luma{1}, fringe_size{1}, fringe_gamma{1}, edge_mix{1};
  double key_shadows{1}, key_midtones{1}, key_highlights{1};
  double spill_shadows{1}, spill_midtones{1}, spill_highlights{1};
  double range_low{.25}, range_high{.75}, range_softness{.2};
  friend bool operator==(const DeltaKeyerSettings&,const DeltaKeyerSettings&)=default;
};
struct DeltaKeyerPatch final {
  std::optional<KeyerScreen> screen{}; std::optional<KeyerView> view{};
  std::optional<KeyerSpill> spill{}; std::optional<KeyerAlpha> source_alpha{};
  std::optional<KeyerReplace> replace{};
  std::optional<Color> screen_color{}, key_reference{}, spill_reference{}, edge_color{};
  std::optional<bool> pre_matte{}, lock_balance{}, lock_tuning{}, invert_solid{}, invert_garbage{};
  std::optional<bool> solid_luminance{}, garbage_luminance{};
  std::optional<double> gain{}, balance{}, pre_blur{}, clean_plate_mix{};
  std::optional<double> pre_threshold{}, pre_softness{}, pre_erode{}, pre_blur_radius{};
  std::optional<double> black_clip{}, white_clip{}, matte_gamma{}, erode_dilate{}, matte_blur{};
  std::optional<double> clean_foreground{}, clean_background{}, restore_fringe{};
  std::optional<double> spill_strength{}, spill_balance{}, spill_luma{}, fringe_size{}, fringe_gamma{}, edge_mix{};
  std::optional<double> key_shadows{}, key_midtones{}, key_highlights{};
  std::optional<double> spill_shadows{}, spill_midtones{}, spill_highlights{};
  std::optional<double> range_low{}, range_high{}, range_softness{};
  friend bool operator==(const DeltaKeyerPatch&,const DeltaKeyerPatch&)=default;
};
struct DeltaKeyerNumber final {
  const char* name; const char* label; const char* section; const char* tip;
  double DeltaKeyerSettings::* member;
  std::optional<double> DeltaKeyerPatch::* patch;
  double minimum, maximum, display_scale;
};
[[nodiscard]] std::span<const DeltaKeyerNumber> delta_keyer_numbers() noexcept;
void apply_delta_keyer_patch(DeltaKeyerSettings&,const DeltaKeyerPatch&);
[[nodiscard]] bool valid_delta_keyer(const DeltaKeyerSettings&) noexcept;
} // namespace vecto::core
