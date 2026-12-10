#include "property_presentation.hpp"
#include "vecto/core/document.hpp"

#include <cstdint>
#include <initializer_list>
#include <limits>
#include <utility>

namespace vecto::core {
namespace {

std::vector<PropertyChoice> indexed(std::initializer_list<std::string_view> labels) {
  std::vector<PropertyChoice> result;
  for (const auto label : labels)
    result.push_back({static_cast<std::int64_t>(result.size()), std::to_string(result.size()),
                      std::string(label)});
  return result;
}

std::vector<PropertyChoice> cloner_options(const PropertyDefinition& definition) {
  const auto id = definition.id;
  if (!definition.choices.empty()) {
    std::vector<PropertyChoice> result;
    for (std::size_t start = 0; start <= definition.choices.size();) {
      const auto end = std::min(definition.choices.find('|', start), definition.choices.size());
      result.push_back({static_cast<std::int64_t>(result.size()), std::to_string(result.size()),
                        definition.choices.substr(start, end - start)});
      start = end + 1;
    }
    return result;
  }
  if (id == kClonerDistribution)
    return {{0, "grid", "Grid"}, {1, "radial", "Radial"}, {2, "path", "Path"},
            {3, "point-cloud", "Point Cloud"}};
  if (id == kClonerSourceMode) return indexed({"Iterate", "Random"});
  if (id == kClonerAppearanceScope) return indexed({"Population", "Per Occurrence"});
  if (id == kClonerViewportDisplay) return indexed({"Auto", "Full", "Bounds", "Points", "Off"});
  if (id == kClonerPathSingle) return indexed({"Start", "Middle", "End"});
  if (id == kClonerAreaShape) {
    auto result = indexed({"Rectangle", "Ellipse", "Circle", "Hexagon", "Triangle",
                           "Inverted Triangle", "Donut", "Reference"});
    result.insert(result.begin(), {8, "8", "None (Count Grid)"});
    return result;
  }
  if (id == kClonerAreaPlacement) return indexed({"Even", "Random"});
  if (id == kClonerAreaAmount) return indexed({"Count", "Density"});
  if (id == kClonerPathRangeScope) return indexed({"Per Contour", "Across Contours"});
  if (id == kClonerPathMethod) return indexed({"Count", "Even", "Step", "Points"});
  if (id == kClonerPathOrientation) return indexed({"Fixed", "Tangent"});
  return {};
}

// Grid, radial and row bounds are the catalog's own.
std::pair<double, double> cloner_range(std::string_view id) {
  if (id.find("count") != std::string_view::npos) return {0.0, kMaximumClonerCount};
  if (id.ends_with("seed"))
    return {static_cast<double>((std::numeric_limits<std::int32_t>::min)()),
            static_cast<double>((std::numeric_limits<std::int32_t>::max)())};
  if (id == kClonerPathContour) return {-1.0, 100000.0};
  if (id == "cloner.transform.value" || id == "cloner.transform.opacity") return {0.0, 1.0};
  if (id == kClonerPathStart || id == kClonerPathEnd || id == kClonerPointCloudDensity)
    return {0.0, 1.0};
  if (id.find("radius") != std::string_view::npos || id == kClonerAreaWidth ||
      id == kClonerAreaHeight || id == kClonerAreaDensity || id == kClonerPathSpeedVariation)
    return {0.0, 1.0e6};
  if (id == kClonerAreaSpacingX || id == kClonerAreaSpacingY || id == kClonerPathStep)
    return {0.000001, 1.0e6};
  return {-1.0e6, 1.0e6};
}

std::string_view cloner_section(std::string_view id) {
  if (id.starts_with("cloner.source.")) return "Sources";
  if (id == "cloner.transform.value" || id == "cloner.transform.opacity" ||
      id == "cloner.transform.color")
    return "Attributes";
  if (id.starts_with("cloner.transform.")) return "Child Transforms";
  if (id == kClonerAppearanceScope) return "Appearance";
  if (id.starts_with("cloner.appearance.")) return "Viewport";
  if (id == kClonerDistribution || id == kClonerPathReference ||
      id == kClonerPointCloudReference || id == kClonerAreaShape || id == kClonerAreaReference ||
      id == kClonerRadialPattern) return "Distribution";
  if (id == kClonerAreaWidth || id == kClonerAreaHeight || id == kClonerAreaInnerRadius) return "Shape";
  if (id.starts_with("cloner.rows.")) return "Rows";
  if (id.starts_with("cloner.grid.x_step.")) return "X Step Transform";
  if (id.starts_with("cloner.grid.y_step.")) return "Y Step Transform";
  if (id.starts_with("cloner.grid.z_step.")) return "Z Step Transform";
  if (id == kClonerGridWrapOffsets || id == kClonerGridOddRowX || id == kClonerGridEvenRowX ||
      id == kClonerGridOddColumnY || id == kClonerGridEvenColumnY ||
      id == kClonerAreaOddRowOffset || id == kClonerAreaEvenRowOffset ||
      id == kClonerAreaPhaseX || id == kClonerAreaPhaseY || id == kClonerRadialPhase ||
      id == kClonerRadialVariation || id == kClonerRadialNormalOffset || id == kClonerRadialSeed) return "Offsets";
  if (id == kClonerPathAlongOffset || id == kClonerPathVariation || id == kClonerPathNormalOffset ||
      id == kClonerPathSpeed || id == kClonerPathSpeedVariation || id == kClonerPathLoop ||
      id == kClonerPathSeed) return "Offset & Motion";
  if (id == kClonerRadialOrientation || id == kClonerRadialAlign || id == kClonerRadialFlip ||
      id == kClonerPathOrientation || id == kClonerPathReverse || id == kClonerPointCloudUseRotation)
    return "Orientation";
  return "Placement";
}

std::string_view cloner_tooltip(std::string_view id) {
  if (id == kClonerPathSpeed)
    return "Path travel per timeline second. Negative values move backward. Enable Loop to wrap.";
  if (id == kClonerPathSpeedVariation)
    return "Seeded random speed added per item, from minus to plus this amount (px/s).";
  if (id == kClonerRadialAvoidDuplicate)
    return "On: omit the duplicate endpoint at exact full turns. Off: keep endpoint-inclusive spacing continuous when animating through 360°.";
  if (id == kClonerRowsWrap)
    return "Wrap odd/even offsets in the fixed layout band. Use a Distribution-space Effector for ordered shifts selected by current position.";
  if (id == kClonerGridWrapOffsets)
    return "Loop odd/even offsets across fixed grid cell boundaries without moving the other rows or columns.";
  return {};
}

}  // namespace

void present_cloner_properties(std::vector<PropertyDefinition>& definitions) {
  for (auto& definition : definitions) {
    const auto id = definition.id;
    if (!id.starts_with("cloner.")) continue;
    definition.section = cloner_section(id);
    definition.tooltip = cloner_tooltip(id);
    if (!id.starts_with("cloner.grid.") && !id.starts_with("cloner.radial.") &&
        !id.starts_with("cloner.rows."))
      std::tie(definition.minimum, definition.maximum) = cloner_range(id);
    if (id == "cloner.transform.value" || id == "cloner.transform.opacity") definition.step = 0.01;
    if (id == kClonerPathSpeed || id == kClonerPathSpeedVariation) definition.unit = " px/s";
    if (definition.type == PropertyType::string) definition.options = cloner_options(definition);
  }
}

}  // namespace vecto::core
