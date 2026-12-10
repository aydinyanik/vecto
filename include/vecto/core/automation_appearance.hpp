#pragma once
// API-014 appearance entries over explicit IDs (docs/slices/API-014-appearance.md): a side-effect free
// describe of each target's base fills and strokes, and entry structure, values, fill material type,
// material parameters, gradient stops and colour components through the desktop's AppearanceCommands
// and ColorCommands. The caller's selection never changes.
#include "vecto/core/appearance.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/material.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kAppearanceTargets = 16, kAppearanceEntries = 32, kAppearanceStops = 256,
                             kAppearanceDescribedStops = 32, kAppearanceMaterialEdits = 48,
                             kAppearanceDashValues = 32, kAppearanceDescribedTracks = 128;

// A material field value: number, Boolean, token, or the six mapping_transform numbers.
using AppearanceFieldValue = std::variant<double, bool, std::string, std::vector<double>>;
using AppearanceField = std::pair<std::string, AppearanceFieldValue>;

struct AppearanceTrackDescription final {
  std::string property;
  bool enabled{};
  std::size_t keys{};
};
struct AppearanceTargetDescription final {
  Uuid id;
  Uuid node;  // a Rasterize node of `id` whose fills these are (target "<object>:<node>")
  std::vector<AppearanceEntry> entries;  // stack order, at most kAppearanceEntries
  std::size_t entry_count{}, style_tags{};
  std::vector<AppearanceTrackDescription> tracks;
  std::size_t track_count{};
};
struct AppearanceDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<AppearanceTargetDescription> targets;
  AutomationState state;
};
class Document;
// An object whose base fills and strokes the Appearance panel edits (not a Paint Layer or Bone).
[[nodiscard]] bool appearance_editable(const Document& document, const Uuid& id);
// The noise material's editable signal settings as named values (enum fields as tokens).
[[nodiscard]] std::vector<AppearanceField> appearance_noise_fields(const ScalarNoiseSettings& noise);

enum class AppearanceEditKind { add, duplicate, remove, move, set, paint, material, gradient, component, source };
struct AppearanceEntryRef final {
  std::string target, entry, stop;  // stop: a gradient stop colour (component only)
};
struct AppearanceEditRequest final {
  AppearanceEditKind kind{AppearanceEditKind::set};
  std::string target, entry;                                // add (target), duplicate/remove/move
  AppearanceEntryKind entry_kind{AppearanceEntryKind::fill};  // add
  AppearancePart part{AppearancePart::all};                   // add: a multi-part generator's part
  std::optional<std::size_t> index;                         // add/duplicate (optional), move (required)
  std::vector<AppearanceEntryRef> entries;                  // set/paint/material/gradient/component
  AppearanceProperties properties;                          // set
  FillMaterialType type{FillMaterialType::solid};           // paint
  std::vector<AppearanceField> fields;                      // material
  std::vector<GradientStop> stops;                          // gradient (ids ignored)
  ColorAnimationComponent component{ColorAnimationComponent::lightness};  // component
  double value{};                                           // component
  // source: the Source of SDF/Pattern/Curvature/Thickness fills (an object ID; empty: Self, or None for Pattern).
  std::string source;
};
struct AppearanceEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created;  // add/duplicate: the new entry
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
