#pragma once
#include <array>
#include <optional>
#include <string_view>
namespace vecto::core {
enum class DisplayLayout { rgb, bgr, dots, slots };
enum class DisplaySpace { object, world };
enum class DisplaySampling { continuous, cells };
enum class DisplayPreset { scanlines, lcd, crt, led, monochrome };
template <class T> inline constexpr auto display_names = std::array<std::string_view, 0>{};
template <class T> inline constexpr auto display_labels = std::array<std::string_view, 0>{};
template <> inline constexpr auto display_names<DisplayLayout> = std::array<std::string_view,4>{"rgb","bgr","dots","slots"};
template <> inline constexpr auto display_labels<DisplayLayout> = std::array<std::string_view,4>{"RGB Stripes","BGR Stripes","Staggered Dots","CRT Slots"};
template <> inline constexpr auto display_names<DisplaySpace> = std::array<std::string_view,2>{"object","world"};
template <> inline constexpr auto display_labels<DisplaySpace> = std::array<std::string_view,2>{"Object","World"};
template <> inline constexpr auto display_names<DisplaySampling> = std::array<std::string_view,2>{"continuous","cells"};
template <> inline constexpr auto display_labels<DisplaySampling> = std::array<std::string_view,2>{"Continuous Image","Sample Each Cell"};
inline constexpr auto kDisplayPresetLabels = std::array<std::string_view,5>{"Scanlines","LCD","CRT","LED","Monochrome"};
template <class T> constexpr std::string_view display_name(T value) noexcept {
  const auto i=static_cast<std::size_t>(value);
  return i<display_names<T>.size() ? display_names<T>[i] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_display(std::string_view text) noexcept {
  for (std::size_t i=0;i<display_names<T>.size();++i)
    if(text==display_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}
struct DisplaySettings final {
  double spacing{6};
  double thickness{0.35};
  double scan_strength{0.65};
  double softness{0.1};
  double angle{0};
  double phase{0};
  double cell_size{8};
  double aspect{1};
  double gap{0.12};
  double rounding{0.1};
  double cell_strength{0};
  double pitch{3};
  double separation{0.1};
  double subpixel_strength{0};
  double brightness{1};
  double contrast{1};
  double tint_amount{0};
  double tint_hue{120};
  double tint_saturation{0.8};
  double emission{0};
  double phosphor{0};
  double band_position{0};
  double band_width{40};
  double band_strength{0};
  double band_speed{0};
  double flicker{0};
  double signal_rate{12};
  int seed{1};
  double row_offset{0};
  double row_dropout{0};
  double cell_dropout{0};
  DisplayLayout layout{DisplayLayout::rgb};
  DisplaySpace space{DisplaySpace::object};
  DisplaySampling sampling{DisplaySampling::continuous};
  friend bool operator==(const DisplaySettings&, const DisplaySettings&) = default;
};
struct DisplayPatch final {
  std::optional<double> spacing;
  std::optional<double> thickness;
  std::optional<double> scan_strength;
  std::optional<double> softness;
  std::optional<double> angle;
  std::optional<double> phase;
  std::optional<double> cell_size;
  std::optional<double> aspect;
  std::optional<double> gap;
  std::optional<double> rounding;
  std::optional<double> cell_strength;
  std::optional<double> pitch;
  std::optional<double> separation;
  std::optional<double> subpixel_strength;
  std::optional<double> brightness;
  std::optional<double> contrast;
  std::optional<double> tint_amount;
  std::optional<double> tint_hue;
  std::optional<double> tint_saturation;
  std::optional<double> emission;
  std::optional<double> phosphor;
  std::optional<double> band_position;
  std::optional<double> band_width;
  std::optional<double> band_strength;
  std::optional<double> band_speed;
  std::optional<double> flicker;
  std::optional<double> signal_rate;
  std::optional<int> seed;
  std::optional<double> row_offset;
  std::optional<double> row_dropout;
  std::optional<double> cell_dropout;
  std::optional<DisplayLayout> layout;
  std::optional<DisplaySpace> space;
  std::optional<DisplaySampling> sampling;
  friend bool operator==(const DisplayPatch&, const DisplayPatch&) = default;
};
struct DisplayParameter final {
  std::string_view property, label, section;
  double DisplaySettings::* member;
  std::optional<double> DisplayPatch::* patch;
  double minimum, maximum, neutral, display_scale;
  bool spatial;
};
inline constexpr std::array<DisplayParameter, 30> kDisplayParameters{{
  {"display.spacing","Spacing","Scanlines",&DisplaySettings::spacing,&DisplayPatch::spacing,0.25,1024,0.25,1,false},
  {"display.thickness","Thickness","Scanlines",&DisplaySettings::thickness,&DisplayPatch::thickness,0,1,0,100,true},
  {"display.scan_strength","Strength","Scanlines",&DisplaySettings::scan_strength,&DisplayPatch::scan_strength,0,1,0,100,true},
  {"display.softness","Softness","Scanlines",&DisplaySettings::softness,&DisplayPatch::softness,0,1,0,100,true},
  {"display.angle","Angle","Scanlines",&DisplaySettings::angle,&DisplayPatch::angle,-3600,3600,0,1,false},
  {"display.phase","Phase","Scanlines",&DisplaySettings::phase,&DisplayPatch::phase,-10000,10000,0,1,true},
  {"display.cell_size","Cell Width","Cells",&DisplaySettings::cell_size,&DisplayPatch::cell_size,0.25,1024,0.25,1,false},
  {"display.aspect","Height / Width","Cells",&DisplaySettings::aspect,&DisplayPatch::aspect,0.1,10,1,1,false},
  {"display.gap","Gap","Cells",&DisplaySettings::gap,&DisplayPatch::gap,0,1,0,100,true},
  {"display.rounding","Rounding","Cells",&DisplaySettings::rounding,&DisplayPatch::rounding,0,1,0,100,true},
  {"display.cell_strength","Grid Strength","Cells",&DisplaySettings::cell_strength,&DisplayPatch::cell_strength,0,1,0,100,true},
  {"display.pitch","Subpixel Pitch","Subpixels",&DisplaySettings::pitch,&DisplayPatch::pitch,0.25,1024,0.25,1,false},
  {"display.separation","Separation","Subpixels",&DisplaySettings::separation,&DisplayPatch::separation,0,1,0,100,true},
  {"display.subpixel_strength","Mask Strength","Subpixels",&DisplaySettings::subpixel_strength,&DisplayPatch::subpixel_strength,0,1,0,100,true},
  {"display.brightness","Brightness","Display Response",&DisplaySettings::brightness,&DisplayPatch::brightness,0,8,1,100,true},
  {"display.contrast","Contrast","Display Response",&DisplaySettings::contrast,&DisplayPatch::contrast,0,4,1,100,true},
  {"display.tint_amount","Tint Amount","Display Response",&DisplaySettings::tint_amount,&DisplayPatch::tint_amount,0,1,0,100,true},
  {"display.tint_hue","Tint Hue","Display Response",&DisplaySettings::tint_hue,&DisplayPatch::tint_hue,0,360,0,1,true},
  {"display.tint_saturation","Tint Saturation","Display Response",&DisplaySettings::tint_saturation,&DisplayPatch::tint_saturation,0,1,0,100,true},
  {"display.emission","Emission","Display Response",&DisplaySettings::emission,&DisplayPatch::emission,0,8,0,100,true},
  {"display.phosphor","Phosphor Softness","Display Response",&DisplaySettings::phosphor,&DisplayPatch::phosphor,0,20,0,1,true},
  {"display.band_position","Band Position","Signal",&DisplaySettings::band_position,&DisplayPatch::band_position,-100000,100000,0,1,true},
  {"display.band_width","Band Width","Signal",&DisplaySettings::band_width,&DisplayPatch::band_width,0.25,4096,0.25,1,true},
  {"display.band_strength","Band Strength","Signal",&DisplaySettings::band_strength,&DisplayPatch::band_strength,0,4,0,100,true},
  {"display.band_speed","Band Speed","Signal",&DisplaySettings::band_speed,&DisplayPatch::band_speed,-4096,4096,0,1,false},
  {"display.flicker","Flicker","Signal",&DisplaySettings::flicker,&DisplayPatch::flicker,0,1,0,100,true},
  {"display.signal_rate","Signal Rate","Signal",&DisplaySettings::signal_rate,&DisplayPatch::signal_rate,0,120,0,1,false},
  {"display.row_offset","Row Offset","Signal",&DisplaySettings::row_offset,&DisplayPatch::row_offset,0,1024,0,1,true},
  {"display.row_dropout","Row Dropout","Signal",&DisplaySettings::row_dropout,&DisplayPatch::row_dropout,0,1,0,100,true},
  {"display.cell_dropout","Dead Cells","Signal",&DisplaySettings::cell_dropout,&DisplayPatch::cell_dropout,0,1,0,100,true},
}};
void apply_display_patch(DisplaySettings&, const DisplayPatch&);
[[nodiscard]] bool valid_display(const DisplaySettings&) noexcept;
[[nodiscard]] DisplayPatch display_preset(DisplayPreset);
[[nodiscard]] bool display_uses_time(const DisplaySettings&, bool has_fields = false) noexcept;
} // namespace vecto::core
