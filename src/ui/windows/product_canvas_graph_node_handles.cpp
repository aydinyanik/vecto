// Canvas handles of the node the Node Graphs panel views (docs/features/procedural-materials.md,
// section 6.3). Geometry and value nodes draw, hit and drag through their kind's handle
// descriptors (graph_node_handles.hpp); FX and Rasterize members keep their FX and gradient
// handles. Every edit goes through the node inspector's path, edit_graph_values.
#include "product_canvas.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace vecto::ui::windows {
namespace {

// An Angle handle sits this far from its centre on screen.
constexpr double kAngleReachPixels = 56.0;
constexpr std::size_t kRadiusGuideSegments = 64;

renderer::ParameterHandleSymbol symbol_of(core::GraphHandleKind kind) noexcept {
  using S = renderer::ParameterHandleSymbol;
  switch (kind) {
    case core::GraphHandleKind::point: return S::axes_xy;
    case core::GraphHandleKind::radius: return S::radius;
    case core::GraphHandleKind::angle: return S::rotation;
    case core::GraphHandleKind::line: return S::spacing_x;
    case core::GraphHandleKind::rectangle: return S::size_xy;
  }
  return S::none;
}

std::size_t handle_index(TransformHandle handle) noexcept {
  return static_cast<std::size_t>(handle) - static_cast<std::size_t>(TransformHandle::graph_node_0);
}

// Wrapped handle copies show while the handle is at most this far from the page, on screen.
constexpr double kWrappedHandleReachPixels = 64.0;

// On a seamless artboard a handle near a repeating edge also shows on the wrapped
// copy, a whole page away (procedural-materials.md section 6.3). World positions of
// the copies of the handle at `world` that land within `reach` world units of the page.
std::vector<core::Point> wrapped_handle_positions(const core::Document& document, const core::Uuid& owner,
                                                  core::Point world, double reach) {
  std::vector<core::Point> positions;
  const auto* board = document.owning_artboard(owner);
  if (!board || board->seamless == core::ArtboardSeamless::off) return positions;
  const auto board_to_world = core::affine_from(board->transform);
  const auto world_to_board = core::inverse(board_to_world);
  if (!world_to_board) return positions;
  const double scale = std::sqrt(std::abs(board_to_world.a * board_to_world.d - board_to_world.b * board_to_world.c));
  const double margin = scale > 1e-12 ? reach / scale : reach;
  const auto local = core::transform_point(*world_to_board, world);
  const int columns = core::artboard_repeats_horizontally(board->seamless) ? 1 : 0;
  const int rows = core::artboard_repeats_vertically(board->seamless) ? 1 : 0;
  for (int j = -rows; j <= rows; ++j) {
    for (int i = -columns; i <= columns; ++i) {
      if (i == 0 && j == 0) continue;
      const core::Point copy{local.x + i * board->width, local.y + j * board->height};
      const bool in_reach = copy.x >= -margin && copy.y >= -margin &&
                        copy.x <= board->width + margin && copy.y <= board->height + margin;
      if (in_reach) positions.push_back(core::transform_point(board_to_world, copy));
    }
  }
  return positions;
}

}  // namespace

std::optional<ProductCanvas::GraphNodeHandleLayout> ProductCanvas::graph_node_handle_layout() const {
  const auto& preview = editor_.node_graphs.graph_viewport_preview();
  if (!preview || editor_.node_graphs.graph_viewport_field()) return std::nullopt;
  const auto& displayed = editor_.session.displayed_document();
  const auto* graph = core::node_graph(displayed, preview->node.graph);
  const auto* wiring = graph ? core::graph_node(*graph, preview->node.node) : nullptr;
  const auto* settings = graph ? core::graph_node_settings(*graph, preview->node.node) : nullptr;
  // A Transform node has no descriptor handles: it shows the Move tool's box (transform_box_layout).
  if (!wiring || !settings ||
      (core::graph_node_handle_descriptors(*settings).empty() && !core::graph_transform_node(*settings))) return std::nullopt;
  const auto& owner = preview->node.graph.owner;
  const auto world = displayed.world_matrix(owner);
  if (!world || !canvas_visible(displayed, owner)) return std::nullopt;
  GraphNodeHandleLayout layout;
  layout.node = preview->node.node;
  layout.graph = graph->id;
  layout.owner = core::graph_authored_ref(editor_.session.document(), preview->node.graph).owner;
  layout.settings = *settings;
  layout.wiring = *wiring;
  layout.owner_world = *world;
  if (preview->input)
    if (const auto* geometry = std::get_if<core::GraphGeometryPtr>(&*preview->input); geometry && *geometry) {
      std::optional<core::Rect> bounds;
      for (const auto& member : (*geometry)->members) {
        if (!member.path) continue;
        const auto box = core::transformed_bounds(member.path->bounds, member.local_matrix);
        bounds = bounds ? core::united(*bounds, box) : box;
      }
      layout.context.input_bounds = bounds;
    }
  const double scale = std::sqrt(std::abs(world->a * world->d - world->b * world->c)) * current_projection().scale;
  if (scale > 1e-12) layout.context.angle_reach = kAngleReachPixels / scale;
  layout.handles = core::graph_node_handles(layout.settings, layout.wiring, graph_node_handle_values(layout),
                                            layout.context);
  if (layout.handles.size() > kGraphNodeHandleCount) layout.handles.resize(kGraphNodeHandleCount);
  return layout;
}

core::GraphHandleValues ProductCanvas::graph_node_handle_values(const GraphNodeHandleLayout& layout) const {
  return [this, owner = layout.owner, graph = layout.graph, settings = layout.settings.id](std::string_view field) {
    return core::animation_base_value(editor_.session.displayed_document(), owner,
                                      core::graph_parameter_property(graph, settings, field));
  };
}

std::vector<core::AnimationPropertyAddress> ProductCanvas::graph_node_field_addresses(
    const GraphNodeHandleLayout& layout, std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto& preview = editor_.node_graphs.graph_viewport_preview();
  const auto& document = editor_.session.document();
  const auto* graph = preview ? core::node_graph(editor_.session.displayed_document(), preview->node.graph) : nullptr;
  if (!graph) return result;
  std::vector<core::Uuid> nodes{layout.node};
  for (const auto& id : preview->selected)
    if (std::ranges::find(nodes, id) == nodes.end()) nodes.push_back(id);
  for (const auto& id : nodes) {
    const auto* wiring = core::graph_node(*graph, id);
    const auto* settings = core::graph_node_settings(*graph, id);
    if (!wiring || !settings || settings->kind != layout.settings.kind ||
        settings->native_type != layout.settings.native_type ||
        core::graph_node_handle_field_wired(*wiring, field)) continue;
    const core::AnimationPropertyAddress address{layout.owner,
        core::graph_parameter_property(layout.graph, settings->id, field)};
    if (core::animation_base_value(document, address.owner, address.property) &&
        std::ranges::find(result, address) == result.end()) result.push_back(address);
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> ProductCanvas::graph_node_handle_addresses(TransformHandle handle) const {
  const auto layout = is_graph_node_handle(handle) ? graph_node_handle_layout() : std::nullopt;
  if (!layout || handle_index(handle) >= layout->handles.size()) return {};
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto field : layout->handles[handle_index(handle)].fields)
    for (auto& address : graph_node_field_addresses(*layout, field)) result.push_back(std::move(address));
  return result;
}

bool ProductCanvas::append_graph_node_handles(renderer::CanvasOverlay& overlay) const {
  if (apply_transform_box_overlay(overlay)) return true;
  const auto layout = graph_node_handle_layout();
  if (!layout || layout->handles.empty()) return false;
  const auto world = [&](core::Point local) { return core::transform_point(layout->owner_world, local); };
  for (std::size_t index = 0; index < layout->handles.size(); ++index) {
    const auto& handle = layout->handles[index];
    overlay.graph_node_handles.push_back(world(handle.position));
    overlay.graph_node_symbols.push_back(symbol_of(handle.kind));
    if (hovered_handle_ && is_graph_node_handle(*hovered_handle_) && handle_index(*hovered_handle_) == index)
      overlay.graph_node_hovered_handle = static_cast<std::uint8_t>(index + 1);
    const double dx = handle.position.x - handle.center.x, dy = handle.position.y - handle.center.y;
    if (handle.kind == core::GraphHandleKind::rectangle) {
      const auto& c = handle.center;
      overlay.graph_node_guides.push_back({world({c.x - dx, c.y - dy}), world({c.x + dx, c.y - dy}),
          world({c.x + dx, c.y + dy}), world({c.x - dx, c.y + dy}), world({c.x - dx, c.y - dy})});
      continue;
    }
    if (handle.kind == core::GraphHandleKind::radius) {
      const double radius = std::hypot(dx, dy);
      std::vector<core::Point> circle;
      circle.reserve(kRadiusGuideSegments + 1);
      for (std::size_t step = 0; step <= kRadiusGuideSegments; ++step) {
        const double angle = 2. * std::numbers::pi * static_cast<double>(step) / static_cast<double>(kRadiusGuideSegments);
        circle.push_back(world({handle.center.x + radius * std::cos(angle), handle.center.y + radius * std::sin(angle)}));
      }
      overlay.graph_node_guides.push_back(std::move(circle));
    }
    if (std::hypot(dx, dy) > 1e-9) overlay.graph_node_guides.push_back({world(handle.center), world(handle.position)});
  }
  // Wrapped copies follow every original, so hover indices stay those of the originals.
  const auto& document = editor_.session.displayed_document();
  const double reach = kWrappedHandleReachPixels / std::max(current_projection().scale, 1e-9);
  for (const auto& handle : layout->handles) {
    for (const auto copy : wrapped_handle_positions(document, layout->owner, world(handle.position), reach)) {
      overlay.graph_node_handles.push_back(copy);
      overlay.graph_node_symbols.push_back(symbol_of(handle.kind));
    }
  }
  return true;
}

std::optional<TransformHandle> ProductCanvas::hit_graph_node_handle(QPointF point) const {
  const auto layout = graph_node_handle_layout();
  if (!layout) return std::nullopt;
  const auto projection = current_projection();
  std::optional<TransformHandle> closest;
  double distance = renderer::kParameterHandleHitRadius;
  const auto& document = editor_.session.displayed_document();
  const double reach = kWrappedHandleReachPixels / std::max(projection.scale, 1e-9);
  for (std::size_t index = 0; index < layout->handles.size(); ++index) {
    const auto world = core::transform_point(layout->owner_world, layout->handles[index].position);
    // A wrapped copy is the same handle: the drag keeps the grab offset of the copy.
    auto positions = wrapped_handle_positions(document, layout->owner, world, reach);
    positions.push_back(world);
    for (const auto position : positions) {
      const auto view = projection.world_to_view(position);
      const double d = std::hypot(view.x - point.x(), view.y - point.y());
      if (d > distance) continue;
      distance = d;
      closest = static_cast<TransformHandle>(static_cast<std::size_t>(TransformHandle::graph_node_0) + index);
    }
  }
  return closest;
}

std::optional<QPointF> ProductCanvas::graph_node_handle_view(std::size_t index) const {
  const auto layout = graph_node_handle_layout();
  if (!layout || index >= layout->handles.size()) return std::nullopt;
  const auto view = current_projection().world_to_view(
      core::transform_point(layout->owner_world, layout->handles[index].position));
  return QPointF(view.x, view.y);
}

bool ProductCanvas::graph_member_selected() const {
  const auto& preview = editor_.node_graphs.graph_viewport_preview();
  const auto effect = editor_.session.selected_effect();
  return preview && effect && effect->definition == preview->node.graph.owner && effect->effect == preview->node.node;
}

bool ProductCanvas::begin_graph_node_handle(TransformHandle handle, QPointF point) {
  if (!is_graph_node_handle(handle)) return false;
  const auto layout = graph_node_handle_layout();
  if (!layout || handle_index(handle) >= layout->handles.size()) return true;
  const auto inverse = core::inverse(layout->owner_world);
  if (!inverse) return true;
  const auto& dragged = layout->handles[handle_index(handle)];
  for (const auto field : dragged.fields) {
    const auto addresses = graph_node_field_addresses(*layout, field);
    const bool editable = !addresses.empty() && std::ranges::all_of(addresses, [this](const auto& address) {
      return core::animation_component_editable(editor_.session.document(), address);
    });
    if (!editable) {
      status_changed_(QStringLiteral("This node setting is locked or driven by its graph"));
      return true;
    }
  }
  if (!editor_.session.begin_transaction("Graph Node Handle Drag").ok) return true;
  active_handle_ = handle;
  gesture_updates_.begin_gesture();
  handle_start_view_ = point;
  handle_start_projection_ = current_projection();
  handle_start_world_inverse_ = *inverse;
  const auto pointer = core::transform_point(*inverse, handle_start_projection_.view_to_world({point.x(), point.y()}));
  graph_node_drag_ = dragged;
  graph_node_grab_ = {pointer.x - dragged.position.x, pointer.y - dragged.position.y};
  return true;
}

bool ProductCanvas::apply_graph_node_handle_sample(QPointF point) {
  if (!active_handle_ || !is_graph_node_handle(*active_handle_)) return false;
  const auto layout = graph_node_handle_layout();
  if (!layout || !graph_node_drag_) return true;
  const auto pointer = core::transform_point(handle_start_world_inverse_,
                                             handle_start_projection_.view_to_world({point.x(), point.y()}));
  const core::Point local{pointer.x - graph_node_grab_.x, pointer.y - graph_node_grab_.y};
  const auto edits = core::graph_node_handle_edit(layout->settings, *graph_node_drag_, local,
                                                  graph_node_handle_values(*layout), layout->context);
  for (const auto& [field, value] : edits) {
    const auto addresses = graph_node_field_addresses(*layout, field);
    if (addresses.empty()) continue;
    const auto result = editor_.node_graphs.edit_graph_values(addresses, value);
    if (!result.ok) {
      failed_(QString::fromStdString(result.message));
      return true;
    }
  }
  submit_scene_and_overlays();
  return true;
}

core::ActionResult ProductCanvas::reset_graph_node_handle(TransformHandle handle) {
  const auto layout = is_graph_node_handle(handle) ? graph_node_handle_layout() : std::nullopt;
  if (!layout || handle_index(handle) >= layout->handles.size()) return {false, "The node handle is unavailable"};
  auto result = editor_.session.begin_transaction("Reset Graph Node Handle");
  if (!result.ok) return result;
  for (const auto field : layout->handles[handle_index(handle)].fields) {
    if (!result.ok) break;
    const auto value = core::graph_node_handle_default(layout->settings, field);
    if (!value) continue;
    result = editor_.node_graphs.edit_graph_values(graph_node_field_addresses(*layout, field), *value);
  }
  if (result.ok) return editor_.session.commit_transaction();
  (void)editor_.session.cancel_transaction();
  return result;
}

}  // namespace vecto::ui::windows
