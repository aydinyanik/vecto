#pragma once
// Tag property nodes: each FX filter of an object's Style tags, each constraint tag and
// its physics tag is a separate property node scope, listing only that item's parameters.
// Sockets keep their canonical animation addresses. FX parameters are animated on the Style
// definition that holds the effect, so graph reads and writes resolve their owner with
// graph_property_owner.
#include "vecto/core/node_graph.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

struct EffectEntry;

struct GraphTagProperty final {
  std::string id, label, group;
  double minimum{-100000}, maximum{100000};
  AnimationValueType type{AnimationValueType::number};
};
// One tag property node: `tag` is the Style tag, constraint tag or (physics) owner object
// the item belongs to; `label` names the node.
struct GraphTagScope final {
  Uuid tag;
  std::string scope, label;
};
// Tag parameter candidates on `owner` in tag order; graph_properties keeps the animatable ones.
[[nodiscard]] std::vector<GraphTagProperty> graph_tag_properties(const Document&, const Uuid& owner);
// The parameters of FX `effect` of Style `definition` (ids effect.<effect>.<field>), as
// graph_tag_properties lists them; FX Graph parameter sockets offer these.
[[nodiscard]] std::vector<GraphTagProperty> graph_effect_properties(const Document&, const Uuid& definition,
                                                                    const EffectEntry& effect);
// The tag property node scopes of `owner` in tag order.
[[nodiscard]] std::vector<GraphTagScope> graph_tag_scopes(const Document&, const Uuid& owner);
// A dropped tag's property nodes, one per item, targeting the object carrying the tag and
// stacked downward from `position`. `tag` is a Style tag, a constraint tag, a physics owner
// object, or one FX filter of the Style tags on `owner`; anything else yields none.
[[nodiscard]] std::vector<PropertyGraphNode> graph_tag_nodes(const Document&, const Uuid& tag, Point position,
                                                             const Uuid& owner = {});
// The scope of a property address: "effect.<id>.", "constraint_tag.<id>." or "physics"
// for the rigid body tag; empty for the object's own properties.
[[nodiscard]] std::string graph_property_scope(std::string_view property);
// The sockets a property node lists: its target's write or read properties in the node's scope.
[[nodiscard]] std::vector<GraphWriteProperty> graph_node_properties(const Document&, const Uuid& target,
                                                                    const PropertyGraphNode&);
// The animation owner of `property` read or written through the object `owner`: the Style
// definition holding an FX parameter's effect, otherwise `owner` itself.
[[nodiscard]] Uuid graph_property_owner(const Document&, const Uuid& owner, std::string_view property);
// The object whose graph tags drive an animation address: the address itself when its owner
// is an object; for an FX parameter of a Style definition, the first `preferred` object
// carrying that Style (else the first one that does).
[[nodiscard]] std::optional<AnimationPropertyAddress> graph_host_address(const Document&, const AnimationPropertyAddress&,
                                                                         std::span<const Uuid> preferred = {});

}  // namespace vecto::core
