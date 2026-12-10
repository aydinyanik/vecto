#pragma once
#include "node_graph_property_controls.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/noise.hpp"
#include <QtCore/QRectF>
#include <QtCore/QStringList>
#include <optional>
#include <vector>

namespace vecto::ui::windows {
// Widget-free presentation of the Noise card: recursive fold groups, linked
// sockets and the Scale/Frequency display convention. Folding is view state only.
struct NodeGraphNoiseRow {
  enum class Kind : std::uint8_t { group, field, linked, remap };
  Kind kind{Kind::field};
  core::NativeGraphProperty spec;
  std::optional<std::size_t> port;
  std::string group;
  int depth{};
  bool expanded{};
  bool shown{true};  // false while an ancestor group is folded
};
inline constexpr std::string_view kNodeGraphNoiseGroupPrefix = "@group:";
inline constexpr std::string_view kNodeGraphNoiseLinkedPrefix = "@linked:";
inline constexpr std::string_view kNodeGraphNoiseRemap = "@noise-remap";
// One Noise setting with its fold path ("Signal", "Mapping"): id "noise.<member>",
// shown in display units (Scale is the reciprocal of frequency).
struct NodeGraphNoiseSetting {
  core::NativeGraphProperty spec;
  std::string group;
};
// The settings of `noise` in card order, without the rows its family does not use: Signal,
// Mapping and Evolution. Shared by the FX
// that carry a scalar noise (MAT-010b). Initial values are the ScalarNoiseSettings defaults.
std::vector<NodeGraphNoiseSetting> node_graph_noise_settings(const core::ScalarNoiseSettings& noise);
// Rows in card order for one Noise node; folded rows stay listed with shown=false. In a
// Material graph Sampling is the Position, Offset, Rotation and Scale sockets, and Mapping shows
// the 3D Offset/Rotation/Scale X/Y/Z rows of unwired vectors (shader-graph.md 5.4).
inline constexpr std::string_view kNodeGraphNoisePosition = "@linked:0";
// A Material graph Noise's Vector3 sockets, ports 0-3: Position, Offset, Rotation, Scale.
inline constexpr std::size_t kNodeGraphMaterialNoiseVectorPorts = 4;
std::string_view node_graph_material_noise_socket_label(std::size_t port);
// The help id of such a socket ("NodeGraphMaterialNoiseOffset"); empty for other ports.
QString node_graph_material_noise_socket_help(std::size_t port);
// The port of such a socket's row ("@linked:2"), if `row` is one.
std::optional<std::size_t> node_graph_material_noise_socket(std::string_view row);
std::vector<NodeGraphNoiseRow> node_graph_noise_rows(const core::PropertyGraphNode& node, const NodeGraphPropertyView& view,
    bool material = false);
bool node_graph_noise_group_expanded(const NodeGraphPropertyView& view, std::string_view path);
// Toggles an authored fold; a temporary hover expansion becomes permanent when clicked.
NodeGraphPropertyView node_graph_noise_toggle(NodeGraphPropertyView view, std::string_view path);
// Wire-drag hover: the deepest hovered group expands temporarily; others collapse.
NodeGraphPropertyView node_graph_noise_hover(NodeGraphPropertyView view,
    const std::vector<std::pair<std::string, QRectF>>& groups, std::optional<QPointF> point);
// Temporarily expands every folded ancestor of the row owning a socket.
NodeGraphPropertyView node_graph_noise_preview(NodeGraphPropertyView view, std::optional<std::size_t> port);
// Scale is the displayed reciprocal of canonical frequency; curves stay canonical.
bool node_graph_noise_reciprocal(std::string_view property);
core::AnimationValue node_graph_noise_display(std::string_view property, core::AnimationValue value);
core::AnimationValue node_graph_noise_canonical(std::string_view property, core::AnimationValue value);
std::optional<QStringList> node_graph_noise_choice_labels(std::string_view property);
std::optional<core::ScalarNoiseProperties> node_graph_noise_patch(std::string_view property, const core::AnimationValue& value);
}
