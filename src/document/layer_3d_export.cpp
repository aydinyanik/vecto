#include "vecto/core/layer_3d_export.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {
namespace {

using Type = Layer3DExportType;

constexpr std::array kFields{
    Layer3DExportField{"layer_3d_export.preset", "Preset", "General", Type::choice, "preset"},
    Layer3DExportField{"layer_3d_export.up_axis", "Up Axis", "General", Type::choice, "up_axis"},
    Layer3DExportField{"layer_3d_export.unit", "Unit", "General", Type::choice, "unit"},
    Layer3DExportField{"layer_3d_export.scale", "Scale", "General", Type::number, "scale"},
    Layer3DExportField{"layer_3d_export.range", "Frame Range", "General", Type::choice, "range"},
    Layer3DExportField{"layer_3d_export.first_frame", "First Frame", "General", Type::number, "first_frame"},
    Layer3DExportField{"layer_3d_export.last_frame", "Last Frame", "General", Type::number, "last_frame"},
    Layer3DExportField{"layer_3d_export.visible_only", "Visible Only", "General", Type::flag, "visible_only"},
    Layer3DExportField{"layer_3d_export.flatten", "Flatten Hierarchy", "General", Type::flag, "flatten"},
    Layer3DExportField{"layer_3d_export.camera", "Camera", "Camera", Type::flag, "camera"},
    Layer3DExportField{"layer_3d_export.meshes", "Meshes", "Meshes", Type::flag, "meshes"},
    Layer3DExportField{"layer_3d_export.normals", "Normals", "Meshes", Type::flag, "normals"},
    Layer3DExportField{"layer_3d_export.uvs", "UVs", "Meshes", Type::flag, "uvs"},
    Layer3DExportField{"layer_3d_export.vertex_colors", "Vertex Colors", "Meshes", Type::flag, "vertex_colors"},
    Layer3DExportField{"layer_3d_export.material_names", "Material Names", "Meshes", Type::flag, "material_names"},
    Layer3DExportField{"layer_3d_export.particles", "Particles", "Particles", Type::flag, "particles"},
    Layer3DExportField{"layer_3d_export.trails", "Trails as Curves", "Particles", Type::flag, "trails"},
    Layer3DExportField{"layer_3d_export.velocity", "Velocity", "Particles", Type::flag, "velocity"},
    Layer3DExportField{"layer_3d_export.age", "Age", "Particles", Type::flag, "age"},
    Layer3DExportField{"layer_3d_export.life", "Life", "Particles", Type::flag, "life"},
    Layer3DExportField{"layer_3d_export.normalized_age", "Normalized Age", "Particles", Type::flag, "normalized_age"},
    Layer3DExportField{"layer_3d_export.color", "Color", "Particles", Type::flag, "color"},
    Layer3DExportField{"layer_3d_export.opacity", "Opacity", "Particles", Type::flag, "opacity"},
    Layer3DExportField{"layer_3d_export.size", "Size", "Particles", Type::flag, "size"},
    Layer3DExportField{"layer_3d_export.orientation", "Orientation", "Particles", Type::flag, "orientation"},
    Layer3DExportField{"layer_3d_export.copy_index", "Copy Index", "Particles", Type::flag, "copy_index"},
    Layer3DExportField{"layer_3d_export.point_clouds", "Dense Point Clouds", "Point Clouds", Type::flag, "point_clouds"},
    Layer3DExportField{"layer_3d_export.point_colors", "Point Colors", "Point Clouds", Type::flag, "point_colors"},
    Layer3DExportField{"layer_3d_export.point_normals", "Point Normals", "Point Clouds", Type::flag, "point_normals"},
    Layer3DExportField{"layer_3d_export.landmarks", "Tracker Landmarks", "Point Clouds", Type::flag, "landmarks"},
    Layer3DExportField{"layer_3d_export.lights", "Lights", "Nulls", Type::flag, "lights"},
    Layer3DExportField{"layer_3d_export.cards", "3D Cards", "Nulls", Type::flag, "cards"},
    Layer3DExportField{"layer_3d_export.splats", "Gaussian Splats", "Nulls", Type::flag, "splats"},
    Layer3DExportField{"layer_3d_export.catchers", "Shadow Catchers", "Nulls", Type::flag, "catchers"},
};

// Up Axis and Unit of each preset (in kLayer3DExportPresets order, Custom first).
struct PresetValues final {
  Layer3DExportUpAxis up_axis;
  Layer3DExportUnit unit;
};
constexpr std::array<PresetValues, 7> kPresetValues{{
    {Layer3DExportUpAxis::y, Layer3DExportUnit::centimeters},  // Custom: not applied
    {Layer3DExportUpAxis::y, Layer3DExportUnit::centimeters},  // Maya
    {Layer3DExportUpAxis::y, Layer3DExportUnit::meters},       // Blender
    {Layer3DExportUpAxis::y, Layer3DExportUnit::meters},       // Houdini
    {Layer3DExportUpAxis::y, Layer3DExportUnit::centimeters},  // 3ds Max
    {Layer3DExportUpAxis::y, Layer3DExportUnit::centimeters},  // Cinema 4D
    {Layer3DExportUpAxis::y, Layer3DExportUnit::meters},       // LightWave
}};

constexpr double kMaximumFrame = 1e7;

// Settings or const settings: the member's address, null for another key.
template <class Settings>
auto* flag_member(Settings& settings, std::string_view key) noexcept {
  using Flag = std::conditional_t<std::is_const_v<Settings>, const bool, bool>;
  if (key == "visible_only") return &settings.visible_only;
  if (key == "flatten") return &settings.flatten;
  if (key == "camera") return &settings.camera;
  if (key == "meshes") return &settings.meshes;
  if (key == "normals") return &settings.normals;
  if (key == "uvs") return &settings.uvs;
  if (key == "vertex_colors") return &settings.vertex_colors;
  if (key == "material_names") return &settings.material_names;
  if (key == "particles") return &settings.particles;
  if (key == "trails") return &settings.trails;
  if (key == "velocity") return &settings.velocity;
  if (key == "age") return &settings.age;
  if (key == "life") return &settings.life;
  if (key == "normalized_age") return &settings.normalized_age;
  if (key == "color") return &settings.color;
  if (key == "opacity") return &settings.opacity;
  if (key == "size") return &settings.size;
  if (key == "orientation") return &settings.orientation;
  if (key == "copy_index") return &settings.copy_index;
  if (key == "point_clouds") return &settings.point_clouds;
  if (key == "point_colors") return &settings.point_colors;
  if (key == "point_normals") return &settings.point_normals;
  if (key == "landmarks") return &settings.landmarks;
  if (key == "lights") return &settings.lights;
  if (key == "cards") return &settings.cards;
  if (key == "splats") return &settings.splats;
  if (key == "catchers") return &settings.catchers;
  return static_cast<Flag*>(nullptr);
}

template <class Settings>
auto* number_member(Settings& settings, std::string_view key) noexcept {
  using Number = std::conditional_t<std::is_const_v<Settings>, const double, double>;
  if (key == "scale") return &settings.scale;
  if (key == "first_frame") return &settings.first_frame;
  if (key == "last_frame") return &settings.last_frame;
  return static_cast<Number*>(nullptr);
}

std::uint8_t choice_index(const Layer3DExportSettings& settings, std::string_view key) noexcept {
  if (key == "preset") return static_cast<std::uint8_t>(settings.preset);
  if (key == "up_axis") return static_cast<std::uint8_t>(settings.up_axis);
  if (key == "unit") return static_cast<std::uint8_t>(settings.unit);
  return static_cast<std::uint8_t>(settings.range);
}

double centimeters_per_unit(Layer3DExportUnit unit) noexcept {
  switch (unit) {
    case Layer3DExportUnit::millimeters: return 0.1;
    case Layer3DExportUnit::centimeters: return 1;
    case Layer3DExportUnit::meters: return 100;
    case Layer3DExportUnit::inches: return 2.54;
    case Layer3DExportUnit::feet: return 30.48;
  }
  return 1;
}

}  // namespace

std::span<const Layer3DExportField> layer_3d_export_fields() noexcept { return kFields; }

const Layer3DExportField* find_layer_3d_export_field(std::string_view id) noexcept {
  const auto found = std::ranges::find(kFields, id, &Layer3DExportField::id);
  return found == kFields.end() ? nullptr : &*found;
}

std::span<const std::string_view> layer_3d_export_choices(std::string_view id) noexcept {
  const auto* field = find_layer_3d_export_field(id);
  if (!field || field->type != Type::choice) return {};
  if (field->key == "preset") return kLayer3DExportPresets;
  if (field->key == "up_axis") return kLayer3DExportUpAxes;
  if (field->key == "unit") return kLayer3DExportUnits;
  return kLayer3DExportRanges;
}

Layer3DExportRangeLimits layer_3d_export_limits(std::string_view id) noexcept {
  const auto* field = find_layer_3d_export_field(id);
  if (!field || field->type != Type::number) return {};
  if (field->key == "scale") return {0.0001, 10000};
  return {-kMaximumFrame, kMaximumFrame};
}

std::optional<Layer3DExportValue> layer_3d_export_value(const Layer3DExportSettings& settings, std::string_view id) {
  const auto* field = find_layer_3d_export_field(id);
  if (!field) return std::nullopt;
  switch (field->type) {
    case Type::flag: return *flag_member(settings, field->key);
    case Type::number: return *number_member(settings, field->key);
    case Type::choice:
      return std::string(layer_3d_export_choices(id)[choice_index(settings, field->key)]);
  }
  return std::nullopt;
}

void apply_layer_3d_export_preset(Layer3DExportSettings& settings, Layer3DExportPreset preset) noexcept {
  settings.preset = preset;
  if (preset == Layer3DExportPreset::custom) return;
  const auto& values = kPresetValues[static_cast<std::size_t>(preset)];
  settings.up_axis = values.up_axis;
  settings.unit = values.unit;
}

std::string set_layer_3d_export_value(Layer3DExportSettings& settings, std::string_view id,
                                      const Layer3DExportValue& value) {
  const auto* field = find_layer_3d_export_field(id);
  if (!field) return "Unknown export setting " + std::string(id);
  if (field->type == Type::flag) {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return std::string(field->label) + " is on or off";
    *flag_member(settings, field->key) = *flag;
    return {};
  }
  if (field->type == Type::number) {
    const auto* number = std::get_if<double>(&value);
    if (!number || !std::isfinite(*number)) return std::string(field->label) + " needs a finite number";
    const auto limits = layer_3d_export_limits(id);
    double stored = std::clamp(*number, limits.minimum, limits.maximum);
    if (field->key != "scale") stored = std::round(stored);
    *number_member(settings, field->key) = stored;
    return {};
  }
  const auto* name = std::get_if<std::string>(&value);
  const auto choices = layer_3d_export_choices(id);
  const auto found = name ? std::ranges::find(choices, *name) : choices.end();
  if (found == choices.end()) return "Invalid " + std::string(field->label);
  const auto index = static_cast<std::uint8_t>(found - choices.begin());
  if (field->key == "preset") {
    apply_layer_3d_export_preset(settings, static_cast<Layer3DExportPreset>(index));
    return {};
  }
  if (field->key == "range") {
    settings.range = static_cast<Layer3DExportRange>(index);
    return {};
  }
  if (field->key == "up_axis") settings.up_axis = static_cast<Layer3DExportUpAxis>(index);
  else settings.unit = static_cast<Layer3DExportUnit>(index);
  // An Up Axis or Unit that no longer matches the preset makes it Custom.
  if (settings.preset != Layer3DExportPreset::custom) {
    const auto& values = kPresetValues[static_cast<std::size_t>(settings.preset)];
    if (values.up_axis != settings.up_axis || values.unit != settings.unit)
      settings.preset = Layer3DExportPreset::custom;
  }
  return {};
}

bool valid_layer_3d_export(const Layer3DExportSettings& settings) noexcept {
  if (static_cast<std::size_t>(settings.preset) >= kLayer3DExportPresets.size() ||
      static_cast<std::size_t>(settings.up_axis) >= kLayer3DExportUpAxes.size() ||
      static_cast<std::size_t>(settings.unit) >= kLayer3DExportUnits.size() ||
      static_cast<std::size_t>(settings.range) >= kLayer3DExportRanges.size())
    return false;
  if (!std::isfinite(settings.scale) || settings.scale < 0.0001 || settings.scale > 10000) return false;
  for (const double frame : {settings.first_frame, settings.last_frame})
    if (!std::isfinite(frame) || std::abs(frame) > kMaximumFrame) return false;
  return true;
}

double layer_3d_export_units_per_centimeter(const Layer3DExportSettings& settings) noexcept {
  return settings.scale / centimeters_per_unit(settings.unit);
}

double layer_3d_export_units_per_pixel(const Layer3DExportSettings& settings) noexcept {
  return 2.54 / 96 * layer_3d_export_units_per_centimeter(settings);
}
}  // namespace vecto::core
