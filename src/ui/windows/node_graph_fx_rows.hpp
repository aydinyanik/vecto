#pragma once
#include "vecto/core/node_graph_native.hpp"
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct EffectEntry;
}

namespace vecto::ui::windows {
struct NodeGraphNoiseRow;
struct NodeGraphPropertyView;

// FX settings on an FX node's card while Node settings is On nodes (procedural-materials.md
// 6.4, MAT-010b). A declarative row schema per FX kind, like the native node schema: label,
// modes, display scale and suffix, and section. Rows edit the FX's own properties
// (effect.<node>.<field>), so keying, Fields and the inspector stay in step. Help is the
// inspector's "effect.item.<field>" text. Controls that cannot be rows (curves, ramps,
// object pickers, element lists) are in Attributes only, which shows every setting of a
// selected FX node in both Node settings modes (owner, 2026-11-14).
inline constexpr std::string_view kNodeGraphFxRowPrefix = "fx:";
// Section headers fold like Noise groups: "@group:fx:<index>:<title>". Only the first section
// starts open; folding is view state.
inline constexpr std::string_view kNodeGraphFxSectionPrefix = "@group:fx:";  // kNodeGraphNoiseGroupPrefix + "fx:"

// One schema row of an FX node: `spec` in display units (ranges and initial value scaled),
// id "fx:<field>". `port` is the input socket left of the row: the parameter socket a value
// wire drives (`driven`), or, for a setting no wire drives yet, a socket numbered after the
// node's inputs that a connection adds (node_graph_socket_rows).
struct NodeGraphFxRow final {
  core::NativeGraphProperty spec;
  std::string section;
  std::optional<std::size_t> port;
  bool driven{};
  // A source row (NodeGraphFxSetting::source): the picked object, its name, and the line under
  // the picker naming what the FX reads ("Source: Owner" while empty).
  bool source{};
  std::optional<core::Uuid> source_value;
  std::string source_name, source_resolved;
};

// The rows of FX member `member` held under `owner` (its Style definition, or the object whose
// graph holds it), in card order. Settings a value wire drives (`driven` lists them) stay in
// place, marked driven. Empty when the FX has no schema yet.
[[nodiscard]] std::vector<NodeGraphFxRow> node_graph_fx_rows(const core::Document& document, const core::Uuid& owner,
                                                            const core::EffectEntry& member,
                                                            const std::vector<std::string>& driven);
// The card's FX rows with section headers. Rows of a folded section stay listed with shown=false.
[[nodiscard]] std::vector<NodeGraphNoiseRow> node_graph_fx_card_rows(const std::vector<NodeGraphFxRow>& rows,
                                                                     const NodeGraphPropertyView& view);
// Whether two row lists lay out the same card (ids, labels, modes, ranges and sections) and
// show the same sources.
[[nodiscard]] bool node_graph_fx_same_rows(const std::vector<NodeGraphFxRow>& a, const std::vector<NodeGraphFxRow>& b);
// Whether `row` is one of the rows above (FX setting or section header).
[[nodiscard]] bool node_graph_fx_card_row(std::string_view row) noexcept;
// The FX field of an "fx:<field>" row; empty for other rows.
[[nodiscard]] std::string_view node_graph_fx_field(std::string_view row) noexcept;
// The help of an FX card row: the inspector's text for a setting, the shared text for a section
// header.
[[nodiscard]] QString node_graph_fx_help(std::string_view row);
// Mode labels of an "fx:<field>" noise mode row, in the order of its values. Other FX mode rows
// carry their kind's labels in NativeGraphProperty::choice_labels.
[[nodiscard]] std::optional<QStringList> node_graph_fx_choice_labels(std::string_view row);
// The suffix and decimals an "fx:<field>" number row shows (" %", "°"; empty for others).
[[nodiscard]] QString node_graph_fx_suffix(std::string_view row);
[[nodiscard]] int node_graph_fx_decimals(std::string_view row, int fallback);
// Stored value to shown value and back (percent rows show 0–100).
[[nodiscard]] core::AnimationValue node_graph_fx_display(std::string_view row, core::AnimationValue value);
[[nodiscard]] core::AnimationValue node_graph_fx_canonical(std::string_view row, core::AnimationValue value);
}  // namespace vecto::ui::windows
