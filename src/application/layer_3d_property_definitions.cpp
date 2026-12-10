#include "layer_3d_property_definitions.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/layer_3d_export.hpp"
#include <array>
#include <span>
#include <string>
#include <algorithm>

namespace vecto::core {
void append_layer_3d_property_definitions(std::vector<PropertyDefinition>& result) {
  // Layer path tracer settings (layer_3d_intent.hpp), in the 3D page's order.
  const auto board_number = [&](std::string_view id, std::string_view label, std::string_view section,
                                double step, int decimals, std::string_view unit = {}, double scale = 1) {
    const auto& spec = *std::ranges::find(kLayer3DNumbers, id, &SolidNumber::id);
    result.push_back({.id = id, .label = label, .type = PropertyType::number, .minimum = spec.minimum,
                      .maximum = spec.maximum, .step = step, .decimals = decimals, .display_scale = scale,
                      .unit = unit, .section = section});
  };
  board_number(kLayer3DSamples, "Samples", "Sampling", 1, 0);
  board_number(kLayer3DAdaptiveThreshold, "Adaptive Threshold", "Sampling", 0.001, 2, "%", 100);
  board_number(kLayer3DAdaptiveMinSamples, "Adaptive Min Samples", "Sampling", 1, 0);
  result.push_back({.id = kLayer3DDenoise, .label = "Denoise", .type = PropertyType::boolean,
                    .section = "Sampling"});
  board_number(kLayer3DDiffuseBounces, "Diffuse", "Bounces", 1, 0);
  board_number(kLayer3DReflectionBounces, "Reflection", "Bounces", 1, 0);
  board_number(kLayer3DRefractionBounces, "Refraction", "Bounces", 1, 0);
  board_number(kLayer3DVolumeBounces, "Volume", "Bounces", 1, 0);
  board_number(kLayer3DDicingRate, "Dicing Rate", "Geometry", 0.1, 1, " px");
  result.push_back({.id = kLayer3DEnvironment, .label = "Environment", .type = PropertyType::string,
                    .options = {{0, "none", "None"}, {1, "fly-studio-03", "Fly Studio 03"},
                                {2, "fluorescent-machinery-room", "Fluorescent Machinery Room"},
                                {3, "neogothic-church-exterior", "Neogothic Church Exterior"},
                                {4, "rock-theatre-viewpoint", "Rock Theatre Viewpoint"},
                                {5, "image", "Image"}},
                    .section = "Environment"});
  board_number(kLayer3DEnvironmentExposure, "Exposure", "Environment", 0.1, 2, " stops");
  board_number(kLayer3DEnvironmentRotation, "Rotation", "Environment", 1, 1, "°");
  result.push_back({.id = kLayer3DShadowQuality, .label = "Shadow Quality", .type = PropertyType::string,
                    .options = {{0, "standard", "Standard"}, {1, "high", "High"}, {2, "very_high", "Very High"}},
                    .section = "Shadows"});
  append_layer_3d_export_definitions(result);
}

void append_layer_3d_export_definitions(std::vector<PropertyDefinition>& result) {
  // File > Export 3D Layer settings (the Export tab), in the tab's order. Not animated.
  const auto options = [](std::string_view id) -> std::vector<PropertyChoice> {
    static constexpr std::array<std::string_view, 7> presets{
        "Custom", "Maya", "Blender", "Houdini", "3ds Max", "Cinema 4D", "LightWave"};
    static constexpr std::array<std::string_view, 2> axes{"Y Up", "Z Up"};
    static constexpr std::array<std::string_view, 5> units{"Millimeters", "Centimeters", "Meters", "Inches", "Feet"};
    static constexpr std::array<std::string_view, 2> ranges{"Playback Range", "Custom"};
    const auto choices = layer_3d_export_choices(id);
    using Labels = std::span<const std::string_view>;
    const Labels labels = id == kLayer3DExportPreset ? Labels(presets)
        : id == kLayer3DExportUpAxis ? Labels(axes) : id == kLayer3DExportUnit ? Labels(units) : Labels(ranges);
    std::vector<PropertyChoice> result;
    for (std::size_t index = 0; index < choices.size(); ++index)
      result.push_back({std::int64_t(index), std::string(choices[index]), std::string(labels[index])});
    return result;
  };
  for (const auto& field : layer_3d_export_fields()) {
    switch (field.type) {
      case Layer3DExportType::flag:
        result.push_back({.id = field.id, .label = field.label, .type = PropertyType::boolean, .section = field.section});
        break;
      case Layer3DExportType::number: {
        const auto limits = layer_3d_export_limits(field.id);
        const bool scale = field.id == kLayer3DExportScale;
        result.push_back({.id = field.id, .label = field.label, .type = PropertyType::number,
                          .minimum = limits.minimum, .maximum = limits.maximum, .step = scale ? 0.1 : 1,
                          .decimals = scale ? 3 : 0, .section = field.section});
        break;
      }
      case Layer3DExportType::choice:
        result.push_back({.id = field.id, .label = field.label, .type = PropertyType::string,
                          .options = options(field.id), .section = field.section});
        break;
    }
  }
}
}
