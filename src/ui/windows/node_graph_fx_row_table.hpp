#pragma once
// EffectProperties must be complete before NodeGraphFxSourceMember names one of its members:
// MSVC picks a pointer-to-member representation per translation unit, and an incomplete class
// gets the general (larger) one. Mixed sizes break NodeGraphFxSetting's layout across files.
#include "vecto/core/appearance.hpp"
#include "vecto/core/effect_types.hpp"

#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {
struct EffectEntry;
struct EffectProperties;
struct ScalarNoiseSettings;
struct Uuid;
}

namespace vecto::ui::windows {

// The EffectProperties member an FX source picker sets (fx_source_picker.hpp).
using NodeGraphFxSourceMember = std::optional<std::optional<core::Uuid>> core::EffectProperties::*;

// The FX row schema of FX node cards (procedural-materials.md 6.4, MAT-010b): one painted
// setting of an FX kind per entry, in card order. Ranges and value types come from the FX's
// own animated property; `scale` turns the stored value into the shown one (100 for percent
// rows). node_graph_fx_rows builds the card rows from it.
struct NodeGraphFxSetting final {
  core::EffectType type;
  std::string_view field, label, section;
  std::span<const std::string_view> values{}, labels{};
  double scale{1};
  std::string_view suffix{};
  double step{1};
  int decimals{2};
  // Whether the row applies to this FX's current settings, like the inspector's mode rows.
  // Takes the FX and this row's field.
  bool (*shown)(const core::EffectEntry&, std::string_view){};
  // The help key in place of "effect.item.<field>", where the inspector shows its own text for
  // this kind (Merge's Apply Mode and Blend). Like the display, the field's first entry sets it.
  std::string_view help{};
  // A source row: the FX's object source, edited with the reference card's picker
  // (NodeGraphReferenceControls) through the inspector's command. `fallback` names what an
  // empty source reads ("Owner"). Not animated on the card; keys stay in Attributes.
  NodeGraphFxSourceMember source{};
  std::string_view fallback{};
};

using NodeGraphFxShown = bool (*)(const core::EffectEntry&, std::string_view);

constexpr NodeGraphFxSetting node_graph_fx_when(NodeGraphFxSetting setting, NodeGraphFxShown shown) {
  setting.shown = shown;
  return setting;
}

// A source row of `type` (see NodeGraphFxSetting::source).
constexpr NodeGraphFxSetting node_graph_fx_source(core::EffectType type, std::string_view field, std::string_view label,
                                                  std::string_view section, NodeGraphFxSourceMember member,
                                                  std::string_view fallback) {
  NodeGraphFxSetting setting{type, field, label, section};
  setting.source = member;
  setting.fallback = fallback;
  return setting;
}

inline constexpr std::array<std::string_view, 0> kNodeGraphFxNone{};
// A table entry with this field inserts the FX's scalar noise settings, from the Noise node's
// own row model (node_graph_noise_settings): its groups become nested sections.
inline constexpr std::string_view kNodeGraphFxNoiseBlock = "@noise";

// Every FX kind's settings, in card order per kind. A field shared by several kinds has the
// same label and display everywhere (the first entry's form is the field's shown form).
[[nodiscard]] std::span<const NodeGraphFxSetting> node_graph_fx_settings();
// The scalar noise an FX of this kind carries, as effect.<id>.noise.<member> names it; null for
// kinds without one.
[[nodiscard]] const core::ScalarNoiseSettings* node_graph_fx_noise(const core::EffectEntry& effect);

}  // namespace vecto::ui::windows
