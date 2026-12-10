#pragma once
// Setup preset interface (docs/plans/setup-presets.md section 6): authored widgets saved with a preset.
// Applying places them as custom properties on the preset's group; each widget drives its targets
// through an ordinary Link Property (Read → Curve Map → Write), so there is no second mapping engine.
#include "vecto/core/animation.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/noise.hpp"

#include <iosfwd>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
}

namespace vecto::application {
enum class SetupMappingMode : std::uint8_t { direct, remap, curve, per_option };
struct SetupMapping final {
  SetupMappingMode mode{SetupMappingMode::direct};
  double input_min{}, input_max{1}, output_min{}, output_max{1};
  std::vector<core::SplineProfilePoint> curve;
  std::vector<double> options;
  friend bool operator==(const SetupMapping&, const SetupMapping&) = default;
};
struct SetupWidget final {
  core::CustomProperty property;  // Label, type, default (value and neutral), range, group, description.
  std::vector<core::AnimationPropertyAddress> targets;
  std::vector<SetupMapping> mappings{};  // One per target; omitted trailing entries are Direct.
  friend bool operator==(const SetupWidget&, const SetupWidget&) = default;
};
struct SetupInterface final {
  std::vector<core::CustomPropertyGroup> groups;
  std::vector<SetupWidget> widgets;  // Attributes order.
  [[nodiscard]] bool empty() const noexcept { return widgets.empty() && groups.empty(); }
  friend bool operator==(const SetupInterface&, const SetupInterface&) = default;
};
inline constexpr std::size_t kSetupWidgetLimit = 256;

// Why `target` cannot be driven by a widget (unsupported type, already linked); nullopt when it can.
[[nodiscard]] std::optional<std::string> setup_target_refusal(const core::Document&, const core::AnimationPropertyAddress&);
// A Direct widget exposing `target`: its type, range and current value become the widget's.
[[nodiscard]] std::optional<SetupWidget> make_setup_widget(const core::Document&, const core::AnimationPropertyAddress& target,
                                                           std::string label);
// Unique labels and targets, valid custom properties, known groups, drivable targets whose type
// matches the widget. Throws std::invalid_argument.
void validate_setup_interface(const core::Document&, const SetupInterface&);
// Target owners and address ids through `ids` (old id text to new id); unmapped targets are dropped.
[[nodiscard]] SetupInterface remap_setup_interface(SetupInterface, const std::unordered_map<std::string, core::Uuid>& ids);
// Presets store widget defaults, never the targets' keys: removes the targets' tracks.
void discard_setup_target_animation(core::Document&, const SetupInterface&);
// Adds the widgets to `group` as custom properties and links every target to its widget.
// Returns an error message, or empty on success.
[[nodiscard]] std::string attach_setup_interface(core::Document&, const core::Uuid& group, const SetupInterface&);
// The manifest section after its "interface" keyword. read throws std::runtime_error.
void write_setup_interface(std::ostream&, const SetupInterface&);
[[nodiscard]] SetupInterface read_setup_interface(std::istream&);
}  // namespace vecto::application
