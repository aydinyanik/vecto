#pragma once
// Export settings of a 3D Layer (File > Export 3D Layer, docs/features/alembic.md section 14):
// what the Alembic export writes and how it converts Vecto's space. Saved with the layer's
// settings; export settings, not animated (an edit always changes the stored value).
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace vecto::core {
inline constexpr std::string_view kLayer3DExportPrefix = "layer_3d_export.";
inline constexpr std::string_view kLayer3DExportPreset = "layer_3d_export.preset";
inline constexpr std::string_view kLayer3DExportUpAxis = "layer_3d_export.up_axis";
inline constexpr std::string_view kLayer3DExportUnit = "layer_3d_export.unit";
inline constexpr std::string_view kLayer3DExportScale = "layer_3d_export.scale";
inline constexpr std::string_view kLayer3DExportRangeId = "layer_3d_export.range";
inline constexpr std::string_view kLayer3DExportFirstFrame = "layer_3d_export.first_frame";
inline constexpr std::string_view kLayer3DExportLastFrame = "layer_3d_export.last_frame";

// Target-application presets: each sets Up Axis and Unit to what that application's Alembic
// importer expects. Alembic files are Y-up by convention; importers of Z-up applications
// convert on import, so every preset writes Y-up.
enum class Layer3DExportPreset : std::uint8_t { custom, maya, blender, houdini, max, cinema4d, lightwave };
inline constexpr std::array<std::string_view, 7> kLayer3DExportPresets{
    "custom", "maya", "blender", "houdini", "3ds_max", "cinema_4d", "lightwave"};
enum class Layer3DExportUpAxis : std::uint8_t { y, z };
inline constexpr std::array<std::string_view, 2> kLayer3DExportUpAxes{"y", "z"};
enum class Layer3DExportUnit : std::uint8_t { millimeters, centimeters, meters, inches, feet };
inline constexpr std::array<std::string_view, 5> kLayer3DExportUnits{
    "millimeters", "centimeters", "meters", "inches", "feet"};
// Playback: the artboard's playback range. Custom: First Frame to Last Frame.
enum class Layer3DExportRange : std::uint8_t { playback, custom };
inline constexpr std::array<std::string_view, 2> kLayer3DExportRanges{"playback", "custom"};

struct Layer3DExportSettings final {
  // General
  Layer3DExportPreset preset{Layer3DExportPreset::custom};
  Layer3DExportUpAxis up_axis{Layer3DExportUpAxis::y};
  Layer3DExportUnit unit{Layer3DExportUnit::centimeters};
  double scale{1};  // Multiplies every position after the unit conversion.
  Layer3DExportRange range{Layer3DExportRange::playback};
  double first_frame{0}, last_frame{100};
  bool visible_only{true};  // Hidden objects are left out (else written hidden).
  bool flatten{false};      // Every object directly under the layer, without its groups.
  // Camera
  bool camera{true};
  // Meshes (3D primitives, extruded solids, glTF meshes and point-cloud meshes)
  bool meshes{true}, normals{true}, uvs{true}, vertex_colors{true}, material_names{true};
  // Particles (simulated 3D Particle Systems): points, optional data and Trails as curves.
  bool particles{true}, trails{true};
  bool velocity{true}, age{true}, life{true}, normalized_age{true};
  bool color{true}, opacity{true}, size{true}, orientation{true}, copy_index{true};
  // Point clouds: Dense Point Clouds as points, and the tracker's solved landmarks.
  bool point_clouds{true}, point_colors{true}, point_normals{true}, landmarks{true};
  // Nulls with animated transforms, to replace in the other application.
  bool lights{true}, cards{true}, splats{true}, catchers{true};
  friend bool operator==(const Layer3DExportSettings&, const Layer3DExportSettings&) = default;
};

using Layer3DExportValue = std::variant<double, bool, std::string>;

// One exported setting: its property address, label and Export tab group.
enum class Layer3DExportType : std::uint8_t { flag, number, choice };
struct Layer3DExportField final {
  std::string_view id, label, section;
  Layer3DExportType type{Layer3DExportType::flag};
  std::string_view key;  // Its name in the saved record.
};
// Every setting in Export tab order.
[[nodiscard]] std::span<const Layer3DExportField> layer_3d_export_fields() noexcept;
[[nodiscard]] const Layer3DExportField* find_layer_3d_export_field(std::string_view id) noexcept;
[[nodiscard]] constexpr bool layer_3d_export_property(std::string_view id) noexcept {
  return id.starts_with(kLayer3DExportPrefix);
}
// The choice names of a choice setting (empty for others), and the numeric range of a number.
[[nodiscard]] std::span<const std::string_view> layer_3d_export_choices(std::string_view id) noexcept;
struct Layer3DExportRangeLimits final { double minimum{}, maximum{}; };
[[nodiscard]] Layer3DExportRangeLimits layer_3d_export_limits(std::string_view id) noexcept;

[[nodiscard]] std::optional<Layer3DExportValue> layer_3d_export_value(const Layer3DExportSettings&,
                                                                      std::string_view id);
// Validates and stores one value; empty on success, else why it was refused. Choosing a preset
// sets Up Axis and Unit; editing those afterwards makes the preset Custom when they differ.
[[nodiscard]] std::string set_layer_3d_export_value(Layer3DExportSettings&, std::string_view id,
                                                    const Layer3DExportValue&);
void apply_layer_3d_export_preset(Layer3DExportSettings&, Layer3DExportPreset) noexcept;
[[nodiscard]] bool valid_layer_3d_export(const Layer3DExportSettings&) noexcept;

// Export units per document pixel (96 px per inch), including Scale.
[[nodiscard]] double layer_3d_export_units_per_pixel(const Layer3DExportSettings&) noexcept;
// Export units per centimetre (camera clip and focus distances are centimetres), including Scale.
[[nodiscard]] double layer_3d_export_units_per_centimeter(const Layer3DExportSettings&) noexcept;
}  // namespace vecto::core
