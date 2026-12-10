#pragma once
// FX Graph automation (docs/features/fx-graph.md, section 7): an FX Graph's nodes and image
// wiring for describe, and node and wiring edits through the editor's FX Graph commands.

#include "vecto/core/automation_effects.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

// A parameter a filter or Merge node's socket drives (section 15): its FX field and source.
struct FxGraphParameterDescription final {
  std::string field;
  std::optional<Uuid> source;
  std::string output;
};
struct FxGraphNodeDescription final {
  Uuid id;
  PropertyGraphNodeKind kind{PropertyGraphNodeKind::fx_stage};
  // The member FX kind (filter nodes and Merge); its parameters use the FX methods by this id.
  std::optional<EffectType> effect;
  Point position;
  // Per image input (value nodes: per value input): the source node and its output name.
  std::vector<std::pair<std::optional<Uuid>, std::string>> inputs;
  std::vector<FxGraphParameterDescription> parameters;
  bool settings_on_card{};  // MAT-010c: the card's "Show Settings on Card"
};
// A control the FX Graph exposes, with its current authored value.
struct FxGraphControlDescription final {
  GraphSocketDefinition socket;
  AnimationValue value{0.0};
};
struct FxGraphDescription final {
  std::optional<LifecycleRefusal> refusal;
  Uuid definition, graph, input;
  std::vector<FxGraphNodeDescription> nodes;
  std::vector<FxGraphControlDescription> controls;
  std::vector<FxNodeGroup> groups;  // node groups (section 18)
};

enum class FxGraphEditKind {
  add_node, connect, disconnect, remove_node, move_node, duplicate_node,
  // Section 15: value nodes, driven parameters, controls and value-node settings.
  add_value_node, drive, undrive, expose, set_value,
  // Section 18: node groups (the graph stays flat; groups organize it).
  group, ungroup,
  // MAT-010c: a node card's "Show Settings on Card" (display state, never animated).
  set_settings_on_card
};
struct FxGraphEditRequest final {
  FxGraphEditKind kind{FxGraphEditKind::add_node};
  EffectRef graph;                     // the FX Graph: {style, effect}
  EffectType type{EffectType::unknown};  // add_node
  Point position;                      // add_node, move_node, duplicate_node (the copy's place)
  std::string node;                    // connect/disconnect: the receiving node; remove_node, move_node,
                                       // duplicate_node
  std::size_t port{};                  // connect/disconnect: its input; expose: a value node's input
  std::string source, output;          // connect, drive: the source node and its named output
                                       // (from Input: "input", "original" or a control id)
  std::string value_kind;              // add_value_node: a value node type id (number, noise, ...)
  std::string field;                   // drive, undrive, expose: the FX parameter (e.g. "blur_radius");
                                       // set_value: the node setting (e.g. "value", "input.0", "socket.<control>")
  std::string name;                    // expose: the control's name (empty: the parameter's)
  std::optional<AnimationValue> value;  // set_value; set_settings_on_card: a Boolean
  std::vector<std::string> nodes;      // group: nodes and group ids of one level; ungroup: group ids
};

}  // namespace vecto::core
