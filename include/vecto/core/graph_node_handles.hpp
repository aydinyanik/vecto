#pragma once
// Canvas handles of graph nodes (docs/features/procedural-materials.md, section 6.3). A node
// kind lists handle descriptors bound to its parameter fields and a coordinate space; the
// canvas draws, hits and drags every node through them, with no canvas code per node. FX
// nodes and Rasterize keep their FX and gradient handles instead.

#include "vecto/core/document_primitives.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

enum class GraphHandleKind : std::uint8_t {
  point,      // a position: fields x and y
  radius,     // a distance from its centre: one field
  angle,      // a direction about its centre, in degrees: one field
  line,       // the end of a vector that starts at its centre: fields x and y
  rectangle,  // a corner of a box centred on its centre: fields width and height
};

// What a handle's coordinates mean. Every space is placed in the owner's local space, where
// graph geometry lives.
enum class GraphHandleSpace : std::uint8_t {
  local,         // owner-local coordinates
  pivot,         // offsets from a Transform node's pivot: its input's bounds centre or fixed point
  noise_domain,  // a Noise node's lattice: lattice = position / domain * frequency - offset
};

struct GraphHandleDescriptor final {
  GraphHandleKind kind{GraphHandleKind::point};
  GraphHandleSpace space{GraphHandleSpace::local};
  std::array<std::string_view, 2> fields{};
  // The descriptor whose handle is this one's centre; none: the space's origin.
  std::optional<std::uint8_t> center{};
  // An enumeration field and the choice it must hold; an empty field: always shown.
  std::string_view when_field{}, when_choice{};
};

// The descriptors of `node`'s kind; empty for nodes without generic handles.
[[nodiscard]] std::span<const GraphHandleDescriptor> graph_node_handle_descriptors(
    const PropertyGraphNode& node) noexcept;

// A parameter field's current (sampled) value, or none when it cannot be read.
using GraphHandleValues = std::function<std::optional<AnimationValue>(std::string_view field)>;

struct GraphHandleContext final {
  std::optional<Rect> input_bounds;  // owner-local bounds of the node's input geometry
  double angle_reach{48};            // owner-local distance of an Angle handle from its centre
};

// One handle placed in owner-local space.
struct GraphNodeHandle final {
  std::uint8_t descriptor{};
  GraphHandleKind kind{GraphHandleKind::point};
  Point position;  // the draggable handle
  Point center;    // what it relates to: a line's start, a radius, angle or rectangle centre
  std::vector<std::string_view> fields;  // the parameters a drag writes
};

// The handles `settings` shows. `wiring` is the node itself, whose connections are its own
// when its settings are linked from another node. A handle whose field is wired, unreadable
// or belongs to another mode is omitted.
[[nodiscard]] std::vector<GraphNodeHandle> graph_node_handles(const PropertyGraphNode& settings,
    const PropertyGraphNode& wiring, const GraphHandleValues& values, const GraphHandleContext& context);

// The field values that bring `handle` to owner-local `point`, kept inside each field's range.
// An angle continues from its current value, so a drag through 180 degrees does not jump.
[[nodiscard]] std::vector<std::pair<std::string_view, double>> graph_node_handle_edit(
    const PropertyGraphNode& settings, const GraphNodeHandle& handle, Point point,
    const GraphHandleValues& values, const GraphHandleContext& context);

// Whether `field` of node `wiring` takes its value from a connected input.
[[nodiscard]] bool graph_node_handle_field_wired(const PropertyGraphNode& wiring, std::string_view field);

// The default of a handle field, which a handle's Reset restores.
[[nodiscard]] std::optional<double> graph_node_handle_default(const PropertyGraphNode& settings,
                                                              std::string_view field);

// A Transform node (the native Transform modifier) shows the Move tool's box on the canvas
// instead of descriptor handles. Its Pivot X/Y offset from this owner-local point: the origin
// in Fixed mode, else its input's bounds centre.
[[nodiscard]] bool graph_transform_node(const PropertyGraphNode& node) noexcept;
[[nodiscard]] std::optional<Point> graph_transform_pivot_origin(const PropertyGraphNode& settings,
    const GraphHandleValues& values, const GraphHandleContext& context);

}  // namespace vecto::core
