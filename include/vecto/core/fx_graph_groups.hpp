#pragma once
// Node groups in an FX Graph (docs/features/fx-graph.md, section 18). The stored graph stays
// flat, so evaluation, validation and the membership invariant never see groups;
// NodeGraphTag::fx_groups only organizes it. The editor shows one level at a time as a view
// graph: each child group is a collapsed `group` card, and inside a group `group_input` /
// `group_output` nodes stand for the wires crossing its boundary. Edits made on a view fold
// back onto the flat graph with the same node ids.
#include "vecto/core/document_primitives.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// One boundary socket of a group: the flat output it stands for. `id` is the socket id in
// views; `name` is the stored name (empty uses a default).
struct FxGroupSocketKey final {
  Uuid id;
  Uuid node;
  std::string socket;
  std::string name;
};

[[nodiscard]] const FxNodeGroup* fx_group(const NodeGraphTag&, const Uuid& id) noexcept;
// True when each entry of `path` is a group whose parent is the entry before it.
[[nodiscard]] bool fx_group_path_valid(const NodeGraphTag&, std::span<const Uuid> path);
// The ids of a group's Group Input and Group Output nodes in views.
[[nodiscard]] Uuid fx_group_input_node(const Uuid& group);
[[nodiscard]] Uuid fx_group_output_node(const Uuid& group);
// A group's boundary (nested groups included): inputs are outputs of outside nodes read
// inside it, outputs are outputs of inside nodes read outside it. Stored order first.
[[nodiscard]] std::vector<FxGroupSocketKey> fx_group_interface(const NodeGraphTag&, const Uuid& group, bool outputs);

// The view of the level `path` names (empty: the top level).
[[nodiscard]] NodeGraphTag fx_group_view(const NodeGraphTag& flat, std::span<const Uuid> path);
// `flat` with the edits `edited` (a changed copy of that level's view) applied.
[[nodiscard]] NodeGraphTag fx_group_fold(const NodeGraphTag& flat, std::span<const Uuid> path,
                                         const NodeGraphTag& edited);
// The flat output a view output stands for: itself, or the output behind a Group Input
// socket or a group card output. Empty for other view sockets.
[[nodiscard]] std::optional<std::pair<Uuid, std::string>> fx_group_flat_output(
    const NodeGraphTag& flat, std::span<const Uuid> path, const Uuid& node, std::string_view socket);
// True when `node` is a view-only node (a group card, Group Input or Group Output).
[[nodiscard]] bool fx_group_view_node(const NodeGraphTag& flat, const Uuid& node);

// Groups the selected nodes and group cards of the level `path` names. A Repeat zone is
// grouped whole or not at all. Returns a refusal, empty on success (`group`: the new id).
[[nodiscard]] std::string fx_group_nodes(NodeGraphTag&, std::span<const Uuid> path, std::span<const Uuid> selection,
                                         std::string name, Uuid& group);
// Dissolves the selected group cards of that level; `selected` lists what they held.
[[nodiscard]] bool fx_ungroup_nodes(NodeGraphTag&, std::span<const Uuid> path, std::span<const Uuid> groups,
                                    std::vector<Uuid>& selected);
// Puts new `nodes` into the innermost group of `path` (nodes made while inside it).
void fx_group_adopt(NodeGraphTag&, std::span<const Uuid> path, std::span<const Uuid> nodes);
// Drops member and socket entries naming nodes the graph no longer has.
void fx_groups_prune(NodeGraphTag&);

}  // namespace vecto::core
