#include "product_canvas.hpp"
#include "vecto/core/field_layers.hpp"
#include "coordinate_mode_row.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

std::optional<core::Point> ProductCanvas::origin_circle() const {
if (editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary)
return std::nullopt;
const auto id = *editor_.session.selection().primary;
const auto& document = editor_.session.displayed_document();
if (const auto* group = document.find_group(id); group && group->composition)
return std::nullopt; // Placements use their source frame, not the empty-group ring.
if (document.motion_tracking.find(id))
return std::nullopt; // A Motion Tracker has no editable transform; its markers live in footage space.
if (document.masks.find(id))
return std::nullopt; // A Mask's box frames its coverage (its manipulation proxy).
if (const auto* field = document.find_field(id);
field && (field->kind == core::FieldKind::selection_set || field->kind == core::FieldKind::index || field->kind == core::FieldKind::time || field->kind == core::FieldKind::sound || field->kind == core::FieldKind::point || field->kind == core::FieldKind::object || field->kind == core::FieldKind::curvature || field->kind == core::FieldKind::particle_property || field->kind == core::FieldKind::data_source)) return std::nullopt;
if (!canvas_visible(document, id) ||
document.find_primitive(id) ||
document.find_path(id) || document.find_text(id) || document.raster.find_image(id))
return std::nullopt;
const auto* transform = document.transform_of(id);
const auto world = document.world_matrix(id);
return transform && world ? std::optional{core::transform_point(*world, transform->origin)}
              : std::nullopt;
}

QString ProductCanvas::layer_refusal(std::initializer_list<std::string_view> channels) const {
  const auto& document = editor_.session.document();
  if (!document.animation_layer_view().record) return {};
  for (const auto& id : editor_.session.selection().ordered)
    for (const auto channel : channels)
      if (const auto refusal = core::selected_layer_channel_refusal(document, id, channel); !refusal.empty())
        return QString::fromStdString(refusal);
  return {};
}

QString ProductCanvas::layer_handle_refusal(TransformHandle handle) const {
  const auto& document = editor_.session.document();
  if (!document.animation_layer_view().record) return {};
  if (handle == TransformHandle::rotate || handle == TransformHandle::field_rotation)
    return layer_refusal({core::kTransformRotation});
  if (handle == TransformHandle::field_position)
    return layer_refusal({core::kTransformPositionX, core::kTransformPositionY});
  // Resize says Scale where the object has it. A transform resize writes Scale and Position, which an
  // Override layer can hold; a shape resize and every other handle write Base.
  if (handle < TransformHandle::rotate) {
    if (auto refusal = layer_refusal({core::kTransformScaleX}); !refusal.isEmpty()) return refusal;
    if (editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::transform)
      return layer_refusal({core::kTransformScaleX, core::kTransformScaleY, core::kTransformPositionX,
                            core::kTransformPositionY});
  }
  return QString::fromStdString(core::selected_layer_base_write_refusal(document));
}

bool ProductCanvas::circle_handle_visible(std::size_t index) const {
return index == 8 || index == 9 || (index == 3 &&
editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::transform);
}

QString ProductCanvas::shape_resize_warning(const core::Document& document) const {
if (editor_.tools.canvas_resize_mode() != core::CanvasResizeMode::shape ||
!editor_.session.selection().primary) return {};
const auto id = *editor_.session.selection().primary;
if (origin_circle()) return {};
// A Background's, image's, video's or Paint Layer's box always scales its transform (begin_handle_drag).
if (const auto* primitive = document.find_primitive(id); primitive && core::artboard_frame_primitive(primitive->kind))
return {};
if (document.raster.find_image(id) || document.raster.find_paint_layer(id)) return {};
const auto* text = document.find_text(id);
const bool area_text = text && text->layout_mode == core::TextLayoutMode::area;
const bool path = document.find_path(id) != nullptr;
const auto* transform = document.transform_of(id);
// Exact matrices retained by parenting are supported unless they contain shear.
const auto decomposed = transform
? core::decompose(core::affine_from(*transform), transform->origin) : std::nullopt;
if ((!document.find_primitive(id) && !path && !area_text) ||
!decomposed || decomposed->affine)
return QStringLiteral("This object cannot resize native geometry here; use Transform mode.");
return {};
}

std::array<QPointF, 10> ProductCanvas::transform_handle_points() const {
if (const auto origin = origin_circle()) {
const auto view = current_projection().world_to_view(*origin);
std::array<QPointF, 10> points{};
points[9] = {view.x, view.y};
// The renderer places these along the working view's axes, which a turned view turns.
const auto orientation = core::make_view_orientation(view_rotation_, {});
const auto east = orientation.vector_to_screen({renderer::kOriginCircleRadius, 0.0});
const auto north = orientation.vector_to_screen({0.0, -renderer::kOriginCircleRadius - 24.0});
points[3] = points[9] + QPointF{east.x, east.y};
points[8] = points[9] + QPointF{north.x, north.y};
return points;
}
const auto& quad = selection_overlay_->selection_quad();
const QPointF top = (quad[0] + quad[1]) * 0.5;
const QPointF right = (quad[1] + quad[2]) * 0.5;
const QPointF bottom = (quad[2] + quad[3]) * 0.5;
const QPointF left = (quad[3] + quad[0]) * 0.5;
const QPointF center = (quad[0] + quad[1] + quad[2] + quad[3]) * 0.25;
QPointF outward = top - center;
const qreal length = std::hypot(outward.x(), outward.y());
outward = length > 1.0e-6 ? outward / length : QPointF{0.0, -1.0};
QPointF pivot = center;
if (editor_.session.selection().primary && !selection_transform_.multiple()) {
const auto id = *editor_.session.selection().primary;
const auto& displayed = editor_.session.displayed_document();
const auto* transform = displayed.transform_of(id);
const auto world = displayed.world_matrix(id);
if (transform && world) {
const auto pivot_world = core::transform_point(*world, transform->origin);
const auto pivot_view = current_projection().world_to_view(pivot_world);
pivot = {pivot_view.x, pivot_view.y};
}
}
return {{quad[0], top, quad[1], right, quad[2], bottom, quad[3], left,
top + outward * 24.0, pivot}};
}

auto ProductCanvas::deformer_handle_layout() const -> DeformerHandleLayout {
DeformerHandleLayout layout;
if (!editor_.session.selection().primary ||
editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) return layout;
const auto id = *editor_.session.selection().primary;
const auto* deformer = editor_.session.displayed_document().find_bend(id);
const auto world = deformer ? editor_.session.displayed_document().world_matrix(id)
                : std::optional<core::AffineTransform>{};
if (!deformer || !world || deformer->kind == core::DeformerKind::julia ||
deformer->kind == core::DeformerKind::spirograph ||
deformer->kind == core::DeformerKind::spline ||
deformer->kind == core::DeformerKind::stroke_width ||
deformer->kind == core::DeformerKind::grid_snap ||
deformer->kind == core::DeformerKind::inflate ||
deformer->kind == core::DeformerKind::angle_snap ||
deformer->kind == core::DeformerKind::slice_extend ||
(deformer->kind == core::DeformerKind::wave &&
 deformer->space_mode == core::DeformerSpaceMode::along_curve)) return layout;
const double center_x = deformer->width * 0.5;
const double center_y = deformer->height * 0.5;
core::Point primary{deformer->width, center_y};
if (deformer->kind == core::DeformerKind::wave) {
primary = {center_x, center_y - deformer->amplitude};
} else if (deformer->kind == core::DeformerKind::twist) {
const double radius = std::min(deformer->width, deformer->height) * 0.35;
const double angle = deformer->strength * std::numbers::pi / 180.0;
primary = {center_x + radius * std::cos(angle),
 center_y + radius * std::sin(angle)};
} else if (deformer->kind == core::DeformerKind::taper) {
const double scale = 1.0 + deformer->amount * 0.01;
primary = deformer->axis == core::BendAxis::horizontal
? core::Point{deformer->width, center_y - center_y * scale}
: core::Point{center_x + center_x * scale, deformer->height};
} else if (deformer->kind == core::DeformerKind::envelope) {
for (std::size_t index = 0; index < 4; ++index) {
layout.points[index] = QPointF{};
}
} else if (deformer->kind == core::DeformerKind::bulge_pinch ||
deformer->kind == core::DeformerKind::circle_inversion) {
primary = {deformer->radial_center.x * deformer->width,
 deformer->radial_center.y * deformer->height};
} else if (deformer->kind == core::DeformerKind::perspective) {
primary = {deformer->width * (1.0 + deformer->perspective_horizontal * 0.25), center_y};
} else if (deformer->kind == core::DeformerKind::noise) {
if (deformer->noise_direction_mode == core::NoiseDirection::normal)
primary = {center_x, center_y - deformer->noise_strength};
else {
const double angle = deformer->noise_direction * std::numbers::pi / 180.0;
primary = {center_x + std::cos(angle) * deformer->noise_strength,
   center_y + std::sin(angle) * deformer->noise_strength};
}
} else if (deformer->kind == core::DeformerKind::mobius) {
const double unit = std::min(deformer->width, deformer->height) * 0.5;
primary = {center_x + unit * deformer->mobius.coefficients[1].x,
 center_y + unit * deformer->mobius.coefficients[1].y};
} else if (deformer->kind == core::DeformerKind::curl) {
primary = {deformer->start * deformer->width, center_y};
}
const auto to_view = [&](core::Point local) {
const auto world_point = core::transform_point(*world, local);
const auto view = current_projection().world_to_view(world_point);
return QPointF{view.x, view.y};
};
if (deformer->kind == core::DeformerKind::envelope) {
const auto corners = shown_envelope_corners(editor_, *deformer);
for (std::size_t index = 0; index < 4; ++index) layout.points[index] = to_view(corners[index]);
layout.count = 4;
return layout;
}
if (deformer->kind == core::DeformerKind::grid_warp) {
const auto knot_count = std::min<std::size_t>(256, deformer->grid_knots.size());
layout.count = knot_count;
for (std::size_t index = 0; index < knot_count; ++index)
layout.points[index] = to_view({deformer->grid_knots[index].position.x * deformer->width,
                       deformer->grid_knots[index].position.y * deformer->height});
if (knot_count != 0) {
const auto selected = std::min(active_deformer_handle_index_, knot_count - 1);
const auto& knot = deformer->grid_knots[selected];
const core::Point position{knot.position.x * deformer->width,
                   knot.position.y * deformer->height};
const core::Point horizontal{knot.handle_u.x * deformer->width,
                     knot.handle_u.y * deformer->height};
const core::Point vertical{knot.handle_v.x * deformer->width,
                   knot.handle_v.y * deformer->height};
layout.points[layout.count++] = to_view({position.x - horizontal.x, position.y - horizontal.y});
layout.points[layout.count++] = to_view({position.x + horizontal.x, position.y + horizontal.y});
layout.points[layout.count++] = to_view({position.x - vertical.x, position.y - vertical.y});
layout.points[layout.count++] = to_view({position.x + vertical.x, position.y + vertical.y});
}
return layout;
}
layout.points[0] = to_view(primary);
layout.count = 1;
if (deformer->kind == core::DeformerKind::bulge_pinch ||
deformer->kind == core::DeformerKind::circle_inversion) {
const auto handles = pinch_handle_points(*deformer);
for (std::size_t i = 0; i < handles.size(); ++i) layout.points[i] = to_view(handles[i]);
layout.count = deformer->kind == core::DeformerKind::circle_inversion ? 2 : handles.size();
} else if (deformer->kind == core::DeformerKind::perspective) {
layout.points[1] = to_view({center_x,
deformer->height * (1.0 + deformer->perspective_vertical * 0.25)});
layout.count = 2;
} else if (deformer->kind == core::DeformerKind::noise) {
const double normalized_frequency = deformer->noise.frequency /
(deformer->noise.frequency + 0.1);
layout.points[1] = to_view({center_x + deformer->width * 0.4 * normalized_frequency, 0.0});
layout.count = 2;
} else if (deformer->kind == core::DeformerKind::curl) {
layout.points[1] = to_view({deformer->end * deformer->width, center_y});
layout.count = 2;
} else if (deformer->kind == core::DeformerKind::wave) {
const double normalized_frequency = deformer->frequency / (deformer->frequency + 4.0);
layout.points[1] = to_view({center_x + deformer->width * 0.4 * normalized_frequency,
                 0.0});
layout.count = 2;
}
return layout;
}

auto ProductCanvas::field_handle_layout() const -> FieldHandleLayout {
FieldHandleLayout layout;
const auto graph_field = editor_.node_graphs.graph_viewport_field();
if (!graph_field && !editor_.session.selection().primary) return layout;
const auto id = graph_field ? graph_field->target : *editor_.session.selection().primary;
const auto& displayed = graph_field ? *graph_field->document : editor_.session.displayed_document();
const auto* field = displayed.find_field(id);
const auto world = field ? displayed.world_matrix(id)
             : std::optional<core::AffineTransform>{};
if (!field || !world || field->kind == core::FieldKind::selection_set || field->kind == core::FieldKind::index || field->kind == core::FieldKind::time || field->kind == core::FieldKind::sound || field->kind == core::FieldKind::point || field->kind == core::FieldKind::object || field->kind == core::FieldKind::curvature || field->kind == core::FieldKind::particle_property || field->kind == core::FieldKind::data_source) return layout;
// Read in 3D and shown through a camera: the Field's real volume, projected.
const auto* volume_board = !graph_field && core::field_read_in_3d(displayed, id) ? displayed.owning_artboard(id) : nullptr;
const auto volume_view = volume_board ? spatial_editor_view(volume_board->id) : std::nullopt;
const auto volume_world = volume_view ? core::spatial_world(displayed, id) : std::nullopt;
const auto through_view = [&](core::SpatialPoint local) -> std::optional<core::Point> {
  const auto at = core::project_spatial_view_point(*volume_view, volume_world->map(local));
  if (!at) return std::nullopt;
  return core::transform_point(core::affine_from(volume_board->transform), *at);
};
const auto transformed = [&](core::Point local) {
  if (volume_world)
    if (const auto at = through_view({local.x, local.y, 0.0})) return *at;
  return core::transform_point(*world, local);
};
const auto add_control = [&](FieldCanvasHandle kind, core::Point point,
                 bool square = false) {
layout.kinds[layout.count] = kind;
layout.controls[layout.count] = point;
layout.square[layout.count] = square;
++layout.count;
};
layout.origin = transformed({});
if (field->kind == core::FieldKind::paint) {
// The object transform already moves and rotates a Paint Field; bound the
// transform box to the painted tiles instead of adding field handles.
layout.local_bounds = field->paint_grid.bounds().value_or(core::Rect{-12.0, -12.0, 24.0, 24.0});
return layout;
}
add_control(FieldCanvasHandle::position, layout.origin);

core::Point rotation_anchor = layout.origin;
if (field->kind == core::FieldKind::linear) {
const double half = field->size.x * 0.5;
layout.local_bounds = {-half, -0.5, field->size.x, 1.0};
layout.guides.push_back({transformed({-half, 0.0}), transformed({half, 0.0})});
add_control(FieldCanvasHandle::width, transformed({half, 0.0}), true);
} else if (field->kind == core::FieldKind::radial ||
field->kind == core::FieldKind::ellipse) {
const double radius_x = (field->kind == core::FieldKind::radial
? std::max(field->size.x, field->size.y) : field->size.x) * 0.5;
const double radius_y = (field->kind == core::FieldKind::radial
? std::max(field->size.x, field->size.y) : field->size.y) * 0.5;
layout.local_bounds = {-radius_x, -radius_y, radius_x * 2.0, radius_y * 2.0};
auto& guide = layout.guides.emplace_back();
guide.reserve(65);
for (int index = 0; index <= 64; ++index) {
const double angle = static_cast<double>(index) * 2.0 * std::numbers::pi / 64.0;
guide.push_back(transformed({std::cos(angle) * radius_x,
                     std::sin(angle) * radius_y}));
}
if (field->kind == core::FieldKind::radial)
add_control(FieldCanvasHandle::radius, transformed({radius_x, 0.0}));
else {
add_control(FieldCanvasHandle::width, transformed({radius_x, 0.0}), true);
add_control(FieldCanvasHandle::height, transformed({0.0, radius_y}), true);
add_control(FieldCanvasHandle::size, transformed({radius_x, -radius_y}));
}
rotation_anchor = transformed({0.0, -radius_y});
} else if (field->kind == core::FieldKind::rectangle ||
field->kind == core::FieldKind::noise) {
const double half_x = field->size.x * 0.5;
const double half_y = field->size.y * 0.5;
layout.local_bounds = {-half_x, -half_y, field->size.x, field->size.y};
layout.guides.push_back({transformed({-half_x, -half_y}),
transformed({half_x, -half_y}), transformed({half_x, half_y}),
transformed({-half_x, half_y}), transformed({-half_x, -half_y})});
add_control(FieldCanvasHandle::width, transformed({half_x, 0.0}), true);
add_control(FieldCanvasHandle::height, transformed({0.0, half_y}), true);
rotation_anchor = transformed({0.0, -half_y});
} else if (field->kind == core::FieldKind::path && field->path_reference) {
const auto* path = displayed.find_path(*field->path_reference);
const auto path_world = displayed.world_matrix(*field->path_reference);
if (path && path_world) for (const auto& contour : path->contours) {
if (contour.anchors.empty()) continue;
auto& guide = layout.guides.emplace_back();
guide.push_back(core::transform_point(*path_world,
                              contour.anchors.front().position));
const std::size_t segment_count = contour.closed ? contour.anchors.size()
: contour.anchors.size() > 1 ? contour.anchors.size() - 1 : 0;
for (std::size_t segment = 0; segment < segment_count; ++segment) {
const auto& first = contour.anchors[segment];
const auto& second = contour.anchors[(segment + 1) % contour.anchors.size()];
const core::Point c1 = first.outgoing
? core::Point{first.position.x + first.outgoing->x,
            first.position.y + first.outgoing->y} : first.position;
const core::Point c2 = second.incoming
? core::Point{second.position.x + second.incoming->x,
            second.position.y + second.incoming->y} : second.position;
for (int sample = 1; sample <= 16; ++sample) {
const double t = static_cast<double>(sample) / 16.0;
const double u = 1.0 - t;
const core::Point local{
u * u * u * first.position.x + 3.0 * u * u * t * c1.x +
    3.0 * u * t * t * c2.x + t * t * t * second.position.x,
u * u * u * first.position.y + 3.0 * u * u * t * c1.y +
    3.0 * u * t * t * c2.y + t * t * t * second.position.y};
guide.push_back(core::transform_point(*path_world, local));
}
}
}
}

layout.rotation_anchor = rotation_anchor;
const core::Point up{-world->c, -world->d};
const double up_length = std::hypot(up.x, up.y);
if (volume_world && (field->kind == core::FieldKind::ellipse || field->kind == core::FieldKind::rectangle ||
    field->kind == core::FieldKind::radial)) {
  // The XY outline above is one face or slice; these guides complete the volume.
  const bool radial = field->kind == core::FieldKind::radial;
  const double x = (radial ? std::max(field->size.x, field->size.y) : field->size.x) * 0.5;
  const double y = (radial ? std::max(field->size.x, field->size.y) : field->size.y) * 0.5;
  const double z = radial ? x : field->depth * 0.5;
  const auto add_guide = [&](std::initializer_list<core::SpatialPoint> points) {
    auto& guide = layout.guides.emplace_back();
    for (const auto& point : points)
      if (const auto at = through_view(point)) guide.push_back(*at);
  };
  if (field->kind == core::FieldKind::rectangle) {
    for (const double side : {-z, z})
      add_guide({{-x, -y, side}, {x, -y, side}, {x, y, side}, {-x, y, side}, {-x, -y, side}});
    for (const double along_x : {-x, x})
      for (const double along_y : {-y, y}) add_guide({{along_x, along_y, -z}, {along_x, along_y, z}});
  } else {
    // Filled locally: a reference into `guides` would dangle when the second guide is added.
    std::vector<core::Point> xz, yz;
    for (int index = 0; index <= 64; ++index) {
      const double angle = 2.0 * std::numbers::pi * index / 64.0;
      if (const auto at = through_view({x * std::cos(angle), 0.0, z * std::sin(angle)})) xz.push_back(*at);
      if (const auto at = through_view({0.0, y * std::cos(angle), z * std::sin(angle)})) yz.push_back(*at);
    }
    layout.guides.push_back(std::move(xz));
    layout.guides.push_back(std::move(yz));
  }
  if (!radial)
    if (const auto at = through_view({0.0, 0.0, z})) add_control(FieldCanvasHandle::depth, *at, true);
}
const double distance = (rotation_anchor == layout.origin ? 42.0 : 28.0) /
std::max(1.0e-9, current_projection().scale);
const core::Point rotation{rotation_anchor.x +
(up_length > 1.0e-9 ? up.x / up_length : 0.0) * distance,
rotation_anchor.y + (up_length > 1.0e-9 ? up.y / up_length : -1.0) * distance};
for (std::size_t index = layout.count; index > 1; --index) {
layout.controls[index] = layout.controls[index - 1];
layout.kinds[index] = layout.kinds[index - 1];
layout.square[index] = layout.square[index - 1];
}
layout.controls[1] = rotation;
layout.kinds[1] = FieldCanvasHandle::rotation;
layout.square[1] = false;
++layout.count;
return layout;
}

std::optional<core::SpatialPoint> ProductCanvas::field_view_local(const core::FieldIntent& field, core::Point canvas) const {
  const auto& displayed = editor_.session.displayed_document();
  if (!core::field_read_in_3d(displayed, field.id)) return std::nullopt;
  const auto* board = displayed.owning_artboard(field.id);
  const auto view = board ? spatial_editor_view(board->id) : std::nullopt;
  const auto world = view ? core::spatial_world(displayed, field.id) : std::nullopt;
  if (!world) return std::nullopt;
  const auto through = [&](core::SpatialPoint local) -> std::optional<core::Point> {
    const auto at = core::project_spatial_view_point(*view, world->map(local));
    if (!at) return std::nullopt;
    return core::transform_point(core::affine_from(board->transform), *at);
  };
  const double x = field.size.x * 0.5, y = field.size.y * 0.5, z = field.depth * 0.5;
  const auto origin = through({});
  if (!origin) return std::nullopt;
  const auto along = [&](core::SpatialPoint end, double half) {
    const auto tip = through(end);
    if (!tip) return 0.0;
    const double dx = tip->x - origin->x, dy = tip->y - origin->y, length = dx * dx + dy * dy;
    if (length <= 1e-12) return 0.0; // End-on: this axis cannot be read from here.
    return ((canvas.x - origin->x) * dx + (canvas.y - origin->y) * dy) / length * half;
  };
  return core::SpatialPoint{along({x, 0, 0}, x), along({0, y, 0}, y), along({0, 0, z}, z)};
}

std::optional<TransformHandle> ProductCanvas::hit_transform_handle(QPointF point) const {
if (node_tool_active_ || corner_tool_active_) return std::nullopt;
const auto graph_field = editor_.node_graphs.graph_viewport_field();
if (editor_.node_graphs.graph_viewport_preview() && !graph_field) {
  // A viewed node shows only its own handles: an FX member its FX handles, others their descriptors.
  if (const auto box = hit_transform_box(point)) return box;
  if (const auto node = hit_graph_node_handle(point)) return node;
  return graph_member_selected() ? hit_effect_handle(point) : std::nullopt;
}
if (const auto box = hit_transform_box(point)) return box;
if (const auto effect = hit_effect_handle(point)) return effect;
if (const auto layout = hit_layout_handle(point)) return layout;
if (const auto perspective = hit_perspective_handle(point)) return perspective;
if (const auto feather = hit_mask_feather_handle(point)) return feather;
const auto maze = maze_handle_layout();
if (maze.visible) {
std::optional<TransformHandle> closest;
double distance=renderer::kParameterHandleHitRadius;
for (std::size_t i=0;i<2;++i) {
const auto view=current_projection().world_to_view(maze.world[i]);
const double d=std::hypot(view.x-point.x(),view.y-point.y());
if (d<=distance) {distance=d;closest=i?TransformHandle::maze_end:TransformHandle::maze_start;}
}
if (closest) return closest;
}
if (graph_field || (editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets &&
editor_.session.selection().ordered.size() == 1 && editor_.session.selection().primary)) {
if (graph_field || (editor_.session.document().find_field(*editor_.session.selection().primary) &&
!editor_.session.document().effective_lock(*editor_.session.selection().primary,
                             core::LockScope::transform))) {
const auto field = field_handle_layout();
const auto projection = current_projection();
std::optional<FieldCanvasHandle> closest;
double distance = std::numeric_limits<double>::infinity();
for (std::size_t index = field.count; index-- > 0;) {
const auto view = projection.world_to_view(field.controls[index]);
const double half = field.kinds[index] == FieldCanvasHandle::position ? 9.0 : renderer::kParameterHandleHitRadius;
if (!QRectF(view.x - half, view.y - half, 2*half, 2*half).contains(point))
continue;
const double dx = point.x()-view.x, dy = point.y()-view.y;
if (dx*dx+dy*dy < distance) { distance=dx*dx+dy*dy; closest=field.kinds[index]; }
}
if (closest) {
if (graph_field) {
  const auto handle = *closest == FieldCanvasHandle::size ? TransformHandle::field_size :
      static_cast<TransformHandle>(unsigned(TransformHandle::field_position) + unsigned(*closest));
  if (!graph_field_handle_editable(handle)) return std::nullopt;
}
switch (*closest) {
case FieldCanvasHandle::position: return TransformHandle::field_position;
case FieldCanvasHandle::rotation: return TransformHandle::field_rotation;
case FieldCanvasHandle::width: return TransformHandle::field_width;
case FieldCanvasHandle::height: return TransformHandle::field_height;
case FieldCanvasHandle::radius: return TransformHandle::field_radius;
case FieldCanvasHandle::size: return TransformHandle::field_size;
case FieldCanvasHandle::depth: return TransformHandle::field_depth;
}
}
}
const auto extrude = extrude_handle_layout();
if (graph_field) return std::nullopt;
if (extrude.visible &&
!editor_.session.document().effective_lock(*editor_.session.selection().primary,
                             core::LockScope::transform)) {
const auto view = current_projection().world_to_view(extrude.world_handle);
if (QRectF(view.x - 12.0, view.y - 12.0, 24.0, 24.0).contains(point))
return TransformHandle::extrude_vector;
}
const auto* selected = point_distribution_intent(editor_.session.document(),*editor_.session.selection().primary);
const auto overlay = selected && !editor_.session.document().effective_lock(
*editor_.session.selection().primary,core::LockScope::transform)
? current_renderer_overlay() : std::nullopt;
if (overlay && overlay->show_cloner_handles) {
const auto projection = current_projection();
std::optional<TransformHandle> closest;
double distance=std::numeric_limits<double>::infinity();
for (std::size_t index = overlay->cloner_handle_count; index-- > 0;) {
const auto view = projection.world_to_view(overlay->cloner_handles[index]);
const double dx=point.x()-view.x,dy=point.y()-view.y;
if (QRectF(view.x - 12.0, view.y - 12.0, 24.0, 24.0).contains(point) &&
dx*dx+dy*dy < distance) {
distance=dx*dx+dy*dy;
closest=static_cast<TransformHandle>(
static_cast<unsigned>(TransformHandle::primitive_parameter_0) + index);
}
}
if (closest) return closest;
}
}
if (const auto primitive = hit_primitive_handle(point)) return primitive;
const auto deformer = deformer_handle_layout();
for (std::size_t index = deformer.count; index-- > 0;) {
const QPointF handle = deformer.points[index];
const auto* bend = editor_.session.document().find_bend(*editor_.session.selection().primary);
const double half = bend && deformer_handle_symbol(*bend,index) != HandleSymbol::none
? renderer::kParameterHandleHitRadius : 9.0;
if (QRectF(handle.x() - half, handle.y() - half, 2*half, 2*half).contains(point)) {
if (editor_.session.selection().primary) {
const auto* selected = editor_.session.document().find_bend(*editor_.session.selection().primary);
if (selected && selected->kind == core::DeformerKind::grid_warp)
return TransformHandle::bend_strength;
}
return index == 0 ? TransformHandle::bend_strength :
index == 1 ? TransformHandle::deformer_secondary :
index == 2 ? TransformHandle::deformer_tertiary :
         TransformHandle::deformer_quaternary;
}
}
if (!selection_overlay_->overlay_visible() ||
editor_.session.selection().ordered.empty() ||
(editor_.tools.widget_mode() != core::CanvasWidgetMode::transform_box && !selection_transform_.multiple())) return std::nullopt;
const auto points = transform_handle_points();
const bool circle = origin_circle().has_value();
for (std::size_t index = points.size(); index-- > 0;) {
if ((circle && !circle_handle_visible(index)) || (selection_transform_.multiple() && index == 9)) continue;
const qreal half = index == 8 ? 6.5 : 5.5;
if (QRectF(points[index].x() - half, points[index].y() - half,
 half * 2.0, half * 2.0).contains(point)) {
return static_cast<TransformHandle>(index);
}
}
return std::nullopt;
}

std::vector<std::pair<core::Uuid,renderer::HingeOverlay>> ProductCanvas::hinge_overlays() const {
  std::vector<std::pair<core::Uuid,renderer::HingeOverlay>> result;
  if(editor_.frame.physics_pending())return result;
  for(const auto& definition:editor_.frame.physics_definitions()) {
    const auto* board=editor_.session.document().find_artboard(definition.world.artboard);if(!board)continue;
    const auto board_matrix=core::affine_from(board->transform);
    for(const auto& hinge:definition.hinges) {
      if(!show_collision_shapes_&&std::ranges::any_of(editor_.session.document().physics.ropes(),[&](const auto& r){return hinge.id.text().starts_with(r.id.text()+"/joint/");}))continue;
      const bool selected=std::ranges::any_of(editor_.session.selection().ordered,[&](const auto& id){const auto* rope=editor_.session.document().physics.rope(id);return hinge.id==id||hinge.id.text().starts_with(id.text()+"/")||(rope&&hinge.id.text().starts_with(rope->id.text()+"/"));});
      if(!selected&&!show_collision_shapes_)continue;
      const auto endpoint=[&](const std::optional<core::Uuid>& owner,core::Point point) {
        if(owner) {
          const auto body=std::ranges::find_if(definition.bodies,[&](const auto& b){return b.intent.owner==*owner;});
          if(body!=definition.bodies.end())if(const auto pose=editor_.frame.physics_clone_pose(*owner))
            if(const auto inv=core::inverse(body->initial))return core::transform_point(*pose,core::transform_point(*inv,point));
          const auto& proxies=editor_.frame.scene().manipulation_proxies;
          const auto proxy=std::ranges::find(proxies,*owner,&core::ManipulationProxy::owner);
          if(body!=definition.bodies.end()&&proxy!=proxies.end())if(const auto inv=core::inverse(body->initial))
            return core::transform_point(proxy->world_matrix,core::transform_point(*inv,point));
        }
        return core::transform_point(board_matrix,point);
      };
      const auto a=endpoint(hinge.a,hinge.anchor_a);auto b=endpoint(hinge.b,hinge.anchor_b);
      if(hinge.settings.kind==core::ConstraintKind::target_spring) {
        auto target=hinge.target.position;
        for(std::size_t i=0;i<2;++i)if(hinge.number_tracks[i])
          if(const auto v=core::sample_track(*hinge.number_tracks[i],editor_.timeline.current_frame()))if(const auto* n=std::get_if<double>(&*v))
            (i?target.y:target.x)=std::clamp(*n,-1e6,1e6);
        b=core::transform_point(board_matrix,target);
      }
      const auto direction=hinge.settings.axis;
      const auto axis=endpoint(hinge.a,{hinge.anchor_a.x+direction.x*10,hinge.anchor_a.y+direction.y*10});
      const auto extent=[&](double meters){return endpoint(hinge.a,{hinge.anchor_b.x+direction.x*meters*definition.world.units_per_meter,
          hinge.anchor_b.y+direction.y*meters*definition.world.units_per_meter});};
      const double length=hinge.settings.kind==core::ConstraintKind::tether?hinge.settings.maximum_length:hinge.settings.rest_length;
      const auto boardInverse=core::inverse(board_matrix);if(!boardInverse)continue;
      const auto localA=core::transform_point(*boardInverse,a),localB=core::transform_point(*boardInverse,b);
      const double separation=std::hypot(localB.x-localA.x,localB.y-localA.y);
      const double restUnits=length*definition.world.units_per_meter;
      const auto rest=separation>1e-9?core::transform_point(board_matrix,
          {localA.x+(localB.x-localA.x)*restUnits/separation,localA.y+(localB.y-localA.y)*restUnits/separation}):a;
      result.push_back({hinge.id,{a,b,selected,hinge.limits_enabled,hinge.lower_angle,hinge.upper_angle,
          std::atan2(axis.y-a.y,axis.x-a.x),hinge.settings.kind,rest,
          extent(hinge.settings.lower_translation),extent(hinge.settings.upper_translation)}});
      const auto& motors=editor_.frame.physics_motors();
      const auto& states=editor_.frame.physics_constraints();
      if(const auto s=std::ranges::find(states,hinge.id,&core::PhysicsConstraintState::id);s!=states.end())result.back().second.broken=s->break_tick>=0;
      if(const auto m=std::ranges::find(motors,hinge.id,&core::PhysicsMotorState::id);m!=motors.end()) {
        auto& overlay=result.back().second;overlay.motor_active=m->enabled;overlay.motor_saturated=m->saturated;overlay.motor_command=m->command;
      }
    }
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> ProductCanvas::spring_target_animation_addresses(QPointF view) const {
  if(editor_.session.selection().ordered.size()!=1)return {};
  const auto id=editor_.session.selection().ordered.front();
  const auto* constraint=editor_.session.displayed_document().physics.find_physics_constraint(id);
  if(!constraint||constraint->cloner||constraint->settings.kind!=core::ConstraintKind::target_spring)return {};
  for(const auto& [owner,overlay]:hinge_overlays())if(owner==id) {
    const auto point=current_projection().world_to_view(overlay.b);
    if(std::max(std::abs(point.x-view.x()),std::abs(point.y-view.y()))<=9)
      return {{id,std::string(core::kConstraintNumbers[0])},{id,std::string(core::kConstraintNumbers[1])}};
  }
  return {};
}

bool ProductCanvas::begin_hinge_drag(QPointF view, Qt::KeyboardModifiers modifiers) {
  if(modifiers==Qt::AltModifier)if(const auto addresses=spring_target_animation_addresses(view);!addresses.empty()) {
    const auto result=editor_.timeline.component_animation_command(addresses,core::ComponentKeyCommand::set);
    if(result.ok){submit_scene_and_overlays();changed_();}
    else failed_(QString::fromStdString(result.message));
    return true;
  }
  if(editor_.session.selection().ordered.size()!=1)return false;
  const auto id=editor_.session.selection().ordered.front();const auto* c=editor_.session.document().physics.find_physics_constraint(id);
  if(c&&c->cloner)return false;
  if(!c)return false;
  const auto* board=editor_.session.document().owning_artboard(id);if(!board)return false;
  const auto* world=editor_.session.document().physics.physics_world(board->id);
  if(!world)return false;
  for(const auto& [owner,overlay]:hinge_overlays())if(owner==id)for(int handle=0;handle<2;++handle) {
    const int i=c->settings.kind==core::ConstraintKind::target_spring?1-handle:handle;
    const bool target=i&&c->settings.kind==core::ConstraintKind::target_spring;
    if(!target&&editor_.timeline.current_frame()!=world->start_frame)continue;
    const auto p=current_projection().world_to_view(i?overlay.b:overlay.a);
    const double dx=std::abs(p.x-view.x()),dy=std::abs(p.y-view.y());
    if(i?std::max(dx,dy)>9:std::hypot(dx,dy)>6)continue;
    const auto& endpoint=i?c->b:c->a;
    const auto matrix=endpoint.owner?editor_.session.document().world_matrix(*endpoint.owner):std::optional{core::affine_from(board->transform)};
    if(!matrix)return false;const auto inv=core::inverse(*matrix);if(!inv)return false;
    const auto offset=target?core::transform_point(*inv,overlay.b):endpoint.offset;
    if(!editor_.session.begin_transaction(target?"Move Spring Target":"Move Constraint Pivot").ok)return false;
    snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
    active_snap_.reset();
    hinge_drag_=HingePivotDrag{i,current_projection().view_to_world({view.x(),view.y()}),offset,*inv};
    grabMouse();return true;
  }
  return false;
}

void ProductCanvas::update_hinge_drag(QPointF view) {
  if(!hinge_drag_)return;
  const auto point=snap_handle_world(
      current_projection().view_to_world({view.x(),view.y()}),
      QGuiApplication::keyboardModifiers());
  const auto start=core::transform_point(hinge_drag_->inverse,hinge_drag_->start);
  const auto local=core::transform_point(hinge_drag_->inverse,point);
  const core::Point offset{hinge_drag_->offset.x+local.x-start.x,hinge_drag_->offset.y+local.y-start.y};
  const auto* c=editor_.session.selection().primary?editor_.session.document().physics.find_physics_constraint(*editor_.session.selection().primary):nullptr;
  core::ActionResult result;
  if(c&&hinge_drag_->endpoint&&c->settings.kind==core::ConstraintKind::target_spring) {
    result=editor_.physics.edit_constraint_property(core::kConstraintNumbers[0],offset.x);
    if(result.ok)result=editor_.physics.edit_constraint_property(core::kConstraintNumbers[1],offset.y);
  } else result=editor_.physics.edit_physics_constraints([&](auto& value){(hinge_drag_->endpoint?value.b:value.a).offset=offset;});
  if(!result.ok)status_changed_(QString::fromStdString(result.message));
  submit_scene();changed_();
}

}  // namespace vecto::ui::windows
