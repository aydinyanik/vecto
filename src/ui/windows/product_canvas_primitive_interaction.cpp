#include "product_canvas.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

ProductCanvas::PrimitiveHandleLayout ProductCanvas::primitive_handle_layout(
    const core::PrimitiveIntent& primitive) noexcept {
  PrimitiveHandleLayout result;
  switch (primitive.kind) {
    case core::PrimitiveKind::barcode: break;
    case core::PrimitiveKind::parametric_3d: break;
    case core::PrimitiveKind::background: case core::PrimitiveKind::material: break;
    case core::PrimitiveKind::rectangle: {
      // Width, Height and the top-right Corner Radius handle.
      const double half_width = primitive.width * 0.5;
      const double half_height = primitive.height * 0.5;
      const double radius = std::clamp(
          primitive.corner_radius, 0.0,
          std::max(0.0, std::min(half_width, half_height)));
      result.local_points = {{{half_width, 0.0}, {0.0, -half_height},
                              {half_width - radius, -half_height}}};
      result.local_bounds = {-half_width, -half_height, primitive.width, primitive.height};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::qr_code: {
      const double half = primitive.qr_code.size / 2;
      result.local_points = {{{half, half}}};
      result.local_bounds = {-half, -half, primitive.qr_code.size, primitive.qr_code.size};
      result.count = 1;
      break;
    }
    case core::PrimitiveKind::pattern_grid: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      result.local_points = {{{x, 0}, {0, -y},
          primitive_polar(std::max(x, y) * 1.3 + 24.0, primitive.pattern_grid.rotation)}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::fractal_curve: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      const auto corner = primitive_rounding_handle({-x, y}, {-x, -y}, {x, y},
          primitive.corner_radius);
      result.local_points = {{{x, 0.0}, {0.0, -y}, {x + 24.0, y}, corner}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::hypocycloid: {
      const double r = primitive.radius;
      result.local_points = {{{r, 0.0}, {r + 24.0, r}, {-r - 24.0, r},
          primitive_polar(r * 1.3 + 24.0, primitive.hypocycloid_phase)}};
      result.local_bounds = {-r, -r, 2.0 * r, 2.0 * r};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::lissajous: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      result.local_points = {{{x, 0.0}, {0.0, -y}, {x + 24.0, y}, {-x - 24.0, y},
          primitive_polar(std::max(x, y) * 1.3 + 24.0, primitive.lissajous_phase)}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 5;
      break;
    }
    case core::PrimitiveKind::circle: {
      const double half_width = primitive.width * 0.5;
      const double half_height = primitive.height * 0.5;
      result.local_points = {{{half_width, 0.0}, {0.0, -half_height}, {half_width, -half_height}}};
      const double left = std::min(-half_width, half_width);
      const double top = std::min(-half_height, half_height);
      result.local_bounds = {left, top, std::abs(primitive.width),
                             std::abs(primitive.height)};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::arc:
    case core::PrimitiveKind::pie: {
      result.local_points = {{
          primitive_polar(primitive.radius,
                          primitive.start_angle + primitive.sweep_angle * 0.5),
          primitive_polar(primitive.radius, primitive.start_angle),
          primitive_polar(primitive.radius,
                          primitive.start_angle + primitive.sweep_angle)}};
      const double extent = std::abs(primitive.radius);
      result.local_bounds = {-extent, -extent, extent * 2.0, extent * 2.0};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::rose:
    case core::PrimitiveKind::maurer_rose: {
      const double extent = primitive.radius;
      const double outer = std::max(extent * 1.2, 24.0);
      result.local_points = {{primitive_polar(extent, primitive.start_angle),
          primitive_polar(outer, primitive.start_angle - 90.0),
          primitive_polar(outer, primitive.start_angle + 90.0),
          primitive_polar(outer, primitive.start_angle + 45.0)}};
      result.local_bounds = {-extent, -extent, extent * 2.0, extent * 2.0};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::star: {
      const double step = primitive.point_count == 0
          ? 0.0 : 180.0 / primitive.point_count;
      const auto outer_vertex = primitive_polar(primitive.radius, -90.0);
      const auto outer_previous = primitive_polar(primitive.inner_radius, -90.0 - step);
      const auto outer_next = primitive_polar(primitive.inner_radius, -90.0 + step);
      const auto inner_vertex = outer_next;
      const auto inner_previous = outer_vertex;
      const auto inner_next = primitive_polar(primitive.radius, -90.0 + step * 2.0);
      // Radius handles use different repeated vertices so zero-radius rounding
      // handles remain independently hittable at the authored sharp corners.
      result.local_points = {{
          primitive_polar(primitive.radius, -90.0 + step * 2.0),
          primitive_polar(primitive.inner_radius, -90.0 + step * 3.0),
          primitive_rounding_handle(outer_vertex, outer_previous, outer_next,
                                    primitive.corner_radius),
          primitive_rounding_handle(inner_vertex, inner_previous, inner_next,
                                    primitive.inner_corner_radius),
          {std::max(std::abs(primitive.radius), std::abs(primitive.inner_radius)) * 1.15,
           0.0}}};
      const double extent = std::max(std::abs(primitive.radius),
                                     std::abs(primitive.inner_radius));
      result.local_bounds = {-extent, -extent, extent * 2.0, extent * 2.0};
      result.count = 5;
      break;
    }
    case core::PrimitiveKind::polygon: {
      const double step = primitive.point_count == 0
          ? 0.0 : 360.0 / primitive.point_count;
      const auto vertex = primitive_polar(primitive.radius, -90.0);
      const auto previous = primitive_polar(primitive.radius, -90.0 - step);
      const auto next = primitive_polar(primitive.radius, -90.0 + step);
      result.local_points = {{
          next,
          primitive_rounding_handle(vertex, previous, next,
                                    primitive.corner_radius),
          {std::abs(primitive.radius) * 1.15, 0.0}, {}, {}}};
      const double extent = std::abs(primitive.radius);
      result.local_bounds = {-extent, -extent, extent * 2.0, extent * 2.0};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::donut: {
      result.local_points = {{primitive_polar(primitive.radius, -90.0),
                              primitive_polar(primitive.inner_radius, -90.0), {}}};
      const double extent = std::max(std::abs(primitive.radius),
                                     std::abs(primitive.inner_radius));
      result.local_bounds = {-extent, -extent, extent * 2.0, extent * 2.0};
      result.count = 2;
      break;
    }
    case core::PrimitiveKind::line: {
      const double half = primitive.width * 0.5;
      result.local_points = {{{half, 0.0}, {}, {}, {}, {}}};
      result.local_bounds = {-half, -2.0, primitive.width, 4.0};
      result.count = 1;
      break;
    }
    case core::PrimitiveKind::arrow: {
      const double x = primitive.width * 0.5;
      const double y = primitive.height * 0.5;
      const double shoulder = x - std::clamp(primitive.head_length, 0.0, primitive.width);
      const double shaft = std::clamp(primitive.thickness, 0.0, primitive.height) * 0.5;
      const core::Point corner{shoulder, y};
      result.local_points = {{{x, 0.0}, {shoulder, -y}, {-x, -shaft},
          {shoulder, 0.0}, primitive_rounding_handle(
              corner, {x, 0.0}, {shoulder, shaft}, primitive.corner_radius)}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 5;
      break;
    }
    case core::PrimitiveKind::capsule: {
      const double x = primitive.width * 0.5;
      const double y = primitive.height * 0.5;
      const core::Point corner{x, -y};
      result.local_points = {{{x, 0.0}, {0.0, -y},
          primitive_rounding_handle(corner, {-x, -y}, {x, y},
                                    primitive.corner_radius), {}, {}}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::cross: {
      const double x = primitive.width * 0.5;
      const double y = primitive.height * 0.5;
      const double arm = std::min({x, y, primitive.thickness * 0.5});
      const core::Point corner{arm, -y};
      result.local_points = {{{x, 0.0}, {0.0, -y}, {arm, -arm},
          primitive_rounding_handle(corner, {-arm, -y}, {arm, -arm},
                                    primitive.corner_radius), {}}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::spiral: {
      result.local_points = {{primitive_polar(primitive.radius, 0.0),
          primitive_polar(primitive.inner_radius, 0.0),
          primitive_polar(primitive.radius, -90.0 + primitive.sweep_angle), {}, {}}};
      const double extent = std::max(primitive.radius, primitive.inner_radius);
      result.local_bounds = {-extent, -extent, extent * 2.0, extent * 2.0};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::gear: {
      const double step = primitive.point_count == 0 ? 0.0 : 90.0 / primitive.point_count;
      const auto tip = primitive_polar(primitive.radius, -90.0 + step);
      const auto previous = primitive_polar(primitive.inner_radius, -90.0);
      const auto next = primitive_polar(primitive.radius, -90.0 + step * 2.0);
      result.local_points = {{primitive_polar(primitive.radius, -90.0 + step * 5.0),
          previous, primitive_polar(primitive.hole_radius, -90.0),
          primitive_rounding_handle(tip, previous, next, primitive.corner_radius),
          {primitive.radius * 1.15, 0.0}}};
      result.local_bounds = {-primitive.radius, -primitive.radius,
                             primitive.radius * 2.0, primitive.radius * 2.0};
      result.count = 5;
      break;
    }
    case core::PrimitiveKind::trapezoid: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      const double top = std::clamp(primitive.top_width, 0.0, primitive.width) * 0.5;
      const core::Point corner{-top, -y};
      result.local_points = {{{x, y}, {0.0, -y}, {top, -y},
          primitive_rounding_handle(corner, {-x, y}, {top, -y},
                                    primitive.corner_radius), {}}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::parallelogram: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      const double shift = std::clamp(primitive.skew, -primitive.width,
                                      primitive.width) * 0.5;
      const core::Point corner{-x + shift, -y};
      result.local_points = {{{x - shift, y}, {0.0, -y}, {shift, -y},
          primitive_rounding_handle(corner, {-x - shift, y}, {x + shift, -y},
                                    primitive.corner_radius), {}, {}}};
      result.local_bounds = {-x - std::abs(shift), -y,
                             primitive.width + std::abs(shift) * 2.0, primitive.height};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::speech_bubble: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      const double half_tail = std::clamp(primitive.top_width, 0.0,
                                          primitive.width) * 0.5;
      const double base_offset = std::clamp(primitive.skew, -x + half_tail,
                                            x - half_tail);
      const double target_x = std::clamp(primitive.start_angle,
                                         -primitive.width * 2.0,
                                         primitive.width * 2.0);
      const double length = std::max(0.0, primitive.head_length);
      // One tip handle edits Target X and Tail Length together.
      result.local_points = {{{x, 0.0}, {0.0, -y},
          {x - std::clamp(primitive.corner_radius, 0.0, std::min(x, y)), -y},
          {base_offset - half_tail, y}, {base_offset + half_tail, y},
          {target_x, y + length}, {}}};
      const double left = std::min(-x, target_x), right = std::max(x, target_x);
      result.local_bounds = {left, -y, right - left, primitive.height + length};
      result.count = 6;
      break;
    }
    case core::PrimitiveKind::heart: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      result.local_points = {{{x, 0.0}, {0.0, y},
          {0.0, -y + std::clamp(primitive.inner_radius, 0.0, primitive.height * 0.45)},
          {x, y - std::clamp(primitive.corner_radius, 0.0, std::min(x, y))}, {}, {}}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::cloud: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      const double irregularity = std::clamp(primitive.inner_radius, 0.0, 0.75);
      result.local_points = {{{x, 0.0}, {0.0, -y}, {x * 1.18, -24.0},
          {x * (1.0 + irregularity), 0.0},
          {x - std::clamp(primitive.corner_radius, 0.0, std::min(x, y)), y},
          {x * 1.18, 24.0}}};
      result.local_bounds = {-x * 1.75, -y * 1.75, x * 3.5, y * 3.5};
      result.count = 6;
      break;
    }
    case core::PrimitiveKind::crescent: {
      result.local_points = {{primitive_polar(primitive.radius, -90.0),
          {primitive.skew, -primitive.inner_radius}, {primitive.skew, 0.0}, {}, {}, {}}};
      const double extent = std::max(primitive.radius,
                                     std::abs(primitive.skew) + primitive.inner_radius);
      result.local_bounds = {-extent, -extent, extent * 2.0, extent * 2.0};
      result.count = 3;
      break;
    }
    case core::PrimitiveKind::teardrop: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      const double tip = std::clamp(primitive.skew, -x, x);
      const double round = std::clamp(primitive.corner_radius, 0.0, std::min(x, y));
      result.local_points = {{{x, y * 0.35}, {0.0, y}, {tip, -y},
                              {tip + round, -y + round}, {}, {}}};
      result.local_bounds = {-x, -y, primitive.width, primitive.height};
      result.count = 4;
      break;
    }
    case core::PrimitiveKind::tetromino: {
      const auto outline = core::tetromino_outline(primitive.tetromino_shape);
      const auto local = [&](core::Point p) {
        return core::Point{p.x * primitive.size, p.y * primitive.size};
      };
      const auto extent = local(outline.extent);
      result.local_bounds = {-extent.x * .5, -extent.y * .5, extent.x, extent.y};
      result.local_points = {{{extent.x * .5, extent.y * .5},
          primitive_rounding_handle(local(outline.vertices.front()),
              local(outline.vertices.back()), local(outline.vertices[1]),
              std::min(primitive.corner_radius, primitive.size * .499999))}};
      result.count = 2;
      break;
    }
    case core::PrimitiveKind::grid: {
      const double x = primitive.width * 0.5, y = primitive.height * 0.5;
      const auto spacing = core::primitive_grid_spacing(primitive);
      result.local_points = {{{-x + spacing.x, -y}, {-x, -y + spacing.y},
                              {x, -y}, {-x, y}, {}, {}}};
      result.local_bounds = {-x - 8.0, -y - 8.0,
                             primitive.width + 16.0, primitive.height + 16.0};
      result.count = 4;
      break;
    }
  }
  return result;
}

std::optional<core::Point> ProductCanvas::map_parameter_point_to_world(
    const core::Uuid& source, core::Point local) const noexcept {
  // A 3D Spline's working plane, local Z = 0, as the editor camera shows it.
  if (editor_.session.displayed_document().splines_3d.find(source))
    return map_spline_3d_point_to_world(source, {local.x, local.y, 0.0});
  const auto source_world = editor_.session.displayed_document().world_matrix(source);
  if (!source_world) return std::nullopt;
  core::Point world = core::transform_point(*source_world, local);
  const auto& scene = editor_.frame.scene();
  const auto proxy = std::ranges::find(
      scene.manipulation_proxies, source, &core::ManipulationProxy::owner);
  const auto item = std::ranges::find_if(
      scene.items, [&](const core::DrawItem& candidate) {
        return candidate.owner == source || candidate.source == source;
      });
  const auto* mappings = proxy != scene.manipulation_proxies.end()
      ? &proxy->modifier_mappings
      : item != scene.items.end() ? &item->modifier_mappings : nullptr;
  if (!mappings) return world;
  for (const auto& mapping : *mappings) {
    if (mapping.projective) {
      const auto inverse = core::inverse(mapping.host_world);
      const auto local = inverse ? mapping.projective->map(core::transform_point(*inverse, world)) : std::nullopt;
      if (!local) return std::nullopt;
      world = core::transform_point(mapping.host_world, *local);
      continue;
    }
    const auto* deformer = editor_.session.displayed_document().find_bend(mapping.modifier);
    if (!deformer) continue;
    const auto inverse = core::inverse(mapping.host_world);
    if (!inverse) return std::nullopt;
    const auto host_local = core::transform_point(*inverse, world);
    world = core::transform_point(
        mapping.host_world, core::bend_point(host_local, *deformer, mapping.scope_bounds));
  }
  return world;
}

std::optional<core::Point> ProductCanvas::unmap_parameter_point_from_world(
    const core::Uuid& source, core::Point world) const noexcept {
  if (editor_.session.displayed_document().splines_3d.find(source))
    return unmap_spline_3d_point_from_world(source, world, 0.0);
  const auto initial = core::perspective_world_to_local(editor_.session.displayed_document(), source, world);
  return initial ? unmap_parameter_point_from_world(source, world, *initial) : std::nullopt;
}

std::optional<core::Point> ProductCanvas::unmap_parameter_point_from_world(
    const core::Uuid& source, core::Point world, core::Point initial) const noexcept {
  core::Point local = initial;
  for (int iteration = 0; iteration < 10; ++iteration) {
    const auto mapped = map_parameter_point_to_world(source, local);
    if (!mapped) return std::nullopt;
    const core::Point residual{mapped->x - world.x, mapped->y - world.y};
    if (std::hypot(residual.x, residual.y) <= 1.0e-7) return local;
    const double step = std::max(1.0e-4,
        (1.0 + std::max(std::abs(local.x), std::abs(local.y))) * 1.0e-6);
    const auto mapped_x = map_parameter_point_to_world(source, {local.x + step, local.y});
    const auto mapped_y = map_parameter_point_to_world(source, {local.x, local.y + step});
    if (!mapped_x || !mapped_y) return std::nullopt;
    const double j00 = (mapped_x->x - mapped->x) / step;
    const double j10 = (mapped_x->y - mapped->y) / step;
    const double j01 = (mapped_y->x - mapped->x) / step;
    const double j11 = (mapped_y->y - mapped->y) / step;
    const double determinant = j00 * j11 - j01 * j10;
    if (!std::isfinite(determinant) || std::abs(determinant) <= 1.0e-12)
      return std::nullopt;
    const core::Point delta{
        (j11 * residual.x - j01 * residual.y) / determinant,
        (-j10 * residual.x + j00 * residual.y) / determinant};
    local = {local.x - delta.x, local.y - delta.y};
    if (!std::isfinite(local.x) || !std::isfinite(local.y)) return std::nullopt;
  }
  const auto mapped = map_parameter_point_to_world(source, local);
  return mapped && std::hypot(mapped->x - world.x, mapped->y - world.y) <= 0.25
      ? std::optional<core::Point>{local} : std::nullopt;
}

std::optional<QRect> ProductCanvas::primitive_parameter_handle_geometry(
    std::size_t index) const {
  const auto overlay = current_renderer_overlay();
  if (!overlay || !overlay->show_primitive_handles ||
      index >= overlay->primitive_handle_count || index >= overlay->primitive_handles.size())
    return std::nullopt;
  const auto point = current_projection().world_to_view(overlay->primitive_handles[index]);
  constexpr int size = 23;
  return QRect(qRound(point.x) - size / 2, qRound(point.y) - size / 2, size, size);
}

std::optional<TransformHandle> ProductCanvas::hit_primitive_handle(
    QPointF point) const {
  if (editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets ||
      editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary ||
      !editor_.session.document().find_primitive(*editor_.session.selection().primary)) return std::nullopt;
  const auto overlay = current_renderer_overlay();
  if (!overlay || !overlay->show_primitive_handles) return std::nullopt;
  const auto projection = current_projection();
  std::optional<TransformHandle> closest;
  double closest_distance = std::numeric_limits<double>::infinity();
  // Larger labeled targets can overlap (e.g. Teardrop tip and tip rounding).
  // Choose the closest center, preserving the previous priority only for ties.
  // Build overlay metadata once per query, not once for each candidate.
  for (auto index = std::min<std::size_t>(overlay->primitive_handle_count, 7); index-- > 0;) {
    const auto center = projection.world_to_view(overlay->primitive_handles[index]);
    const double dx = point.x() - center.x, dy = point.y() - center.y;
    if (std::abs(dx) > renderer::kParameterHandleHitRadius ||
        std::abs(dy) > renderer::kParameterHandleHitRadius) continue;
    const double distance = dx * dx + dy * dy;
    if (distance < closest_distance) {
      closest_distance = distance;
      closest = static_cast<TransformHandle>(
          static_cast<unsigned>(TransformHandle::primitive_parameter_0) + index);
    }
  }
  return closest;
}

void ProductCanvas::configure_primitive_parameter_widgets(
    const core::PrimitiveIntent& primitive) {
  const std::size_t field_count = core::artboard_frame_primitive(primitive.kind) ? 0 :
      primitive.kind == core::PrimitiveKind::circle ? 2 :
      (primitive.kind == core::PrimitiveKind::arc ||
       primitive.kind == core::PrimitiveKind::pie) ? 3 :
      primitive.kind == core::PrimitiveKind::star ? 5 :
      primitive.kind == core::PrimitiveKind::polygon ? 3 :
      primitive.kind == core::PrimitiveKind::line ? 1 :
      primitive.kind == core::PrimitiveKind::arrow ? 5 :
      (primitive.kind == core::PrimitiveKind::capsule ||
       primitive.kind == core::PrimitiveKind::rectangle) ? 3 :
      primitive.kind == core::PrimitiveKind::cross ? 4 :
      primitive.kind == core::PrimitiveKind::spiral ? 3 :
      primitive.kind == core::PrimitiveKind::gear ? 5 :
      primitive.kind == core::PrimitiveKind::speech_bubble ? 7 :
      primitive.kind == core::PrimitiveKind::heart ? 4 :
      primitive.kind == core::PrimitiveKind::cloud ? 6 :
      primitive.kind == core::PrimitiveKind::crescent ? 3 :
      primitive.kind == core::PrimitiveKind::teardrop ? 4 :
      primitive.kind == core::PrimitiveKind::grid ? 4 :
      primitive.kind == core::PrimitiveKind::rose ? 4 :
      primitive.kind == core::PrimitiveKind::maurer_rose ? 4 :
      primitive.kind == core::PrimitiveKind::lissajous ? 5 :
      primitive.kind == core::PrimitiveKind::hypocycloid ? 4 :
      primitive.kind == core::PrimitiveKind::fractal_curve ? 4 :
      primitive.kind == core::PrimitiveKind::pattern_grid ? 3 :
      primitive.kind == core::PrimitiveKind::qr_code ? 1 :
      primitive.kind == core::PrimitiveKind::barcode ? 0 :
      (primitive.kind == core::PrimitiveKind::trapezoid ||
       primitive.kind == core::PrimitiveKind::parallelogram) ? 4 : 2;
  std::array<double, 7> values{};
  std::array<double, 7> defaults{};
  std::array<const char*, 7> labels{"", "", "", "", "", "", ""};
  std::array<double, 7> minimums{};
  std::array<double, 7> maximums{1000000.0, 1000000.0, 1000000.0,
                                 1000000.0, 1000000.0, 1000000.0, 1000000.0};
  switch (primitive.kind) {
    case core::PrimitiveKind::background: case core::PrimitiveKind::material: break;
    case core::PrimitiveKind::barcode: case core::PrimitiveKind::parametric_3d: break;
    case core::PrimitiveKind::qr_code:
      values = {primitive.qr_code.size}; defaults = {240.0}; labels = {"Size"}; break;
    case core::PrimitiveKind::pattern_grid:
      values = {primitive.width, primitive.height, primitive.pattern_grid.rotation};
      defaults = {400.0, 400.0, 0.0}; labels = {"W", "H", "Rotation"};
      minimums[2] = -36000.0; maximums[2] = 36000.0;
      break;
    case core::PrimitiveKind::fractal_curve:
      values = {primitive.width, primitive.height,
          static_cast<double>(primitive.fractal_order), primitive.corner_radius};
      defaults = {240.0, 240.0, 3.0, 0.0}; labels = {"W", "H", "Order", "Round"};
      minimums = {0.0, 0.0, 1.0, 0.0}; maximums[2] = core::kFractalCurveMaxOrder;
      break;
    case core::PrimitiveKind::hypocycloid:
      values = {primitive.radius, static_cast<double>(primitive.hypocycloid_cusps),
          static_cast<double>(primitive.hypocycloid_levels), primitive.hypocycloid_phase};
      defaults = {120.0, 7.0, 5.0, 0.0}; labels = {"R", "Cusps", "Levels", "Phase"};
      minimums = {0.0, 3.0, 1.0, -36000.0};
      maximums[1] = 64.0; maximums[2] = 62.0; maximums[3] = 36000.0;
      break;
    case core::PrimitiveKind::lissajous:
      values = {primitive.width, primitive.height,
          static_cast<double>(primitive.lissajous_frequency_x),
          static_cast<double>(primitive.lissajous_frequency_y), primitive.lissajous_phase};
      defaults = {240.0, 240.0, 3.0, 2.0, 90.0};
      labels = {"W", "H", "X Freq", "Y Freq", "Phase\xB0"};
      minimums = {0.0, 0.0, 1.0, 1.0, -36000.0};
      maximums[2] = maximums[3] = 64.0;
      maximums[4] = 36000.0;
      break;
    case core::PrimitiveKind::rose:
      values = {primitive.radius, static_cast<double>(primitive.rose_numerator),
                static_cast<double>(primitive.rose_denominator), primitive.start_angle};
      defaults = {120.0, 5.0, 1.0, 0.0}; labels = {"R", "p", "q", "Rot°"};
      minimums = {0.0, 1.0, 1.0, -36000.0};
      maximums[1] = maximums[2] = 64.0;
      break;
    case core::PrimitiveKind::maurer_rose:
      values = {primitive.radius, static_cast<double>(primitive.maurer_rose_n),
                static_cast<double>(primitive.maurer_rose_d), primitive.start_angle};
      defaults = {120.0, 7.0, 29.0, 0.0}; labels = {"R", "n", "d\xB0", "Rot\xB0"};
      minimums = {0.0, 1.0, 1.0, -36000.0};
      maximums[1] = maximums[2] = 360.0; maximums[3] = 36000.0;
      break;
    case core::PrimitiveKind::circle:
      values = {primitive.width, primitive.height};
      defaults = {240.0, 240.0}; labels = {"W", "H"}; break;
    case core::PrimitiveKind::arc:
    case core::PrimitiveKind::pie:
      values = {primitive.radius, primitive.start_angle, primitive.sweep_angle};
      defaults = {120.0, -90.0, 90.0}; labels = {"R", "S°", "E°"};
      minimums = {0.0, -36000.0, -36000.0}; break;
    case core::PrimitiveKind::star:
      values = {static_cast<double>(primitive.point_count), primitive.radius,
                primitive.inner_radius, primitive.corner_radius,
                primitive.inner_corner_radius};
      defaults = {5.0, 120.0, 60.0, 0.0, 0.0};
      labels = {"P", "OR", "IR", "ORnd", "IRnd"};
      minimums = {3.0, 0.0, 0.0, 0.0, 0.0}; break;
    case core::PrimitiveKind::polygon:
      values = {static_cast<double>(primitive.point_count), primitive.radius,
                primitive.corner_radius};
      defaults = {6.0, 120.0, 0.0}; labels = {"P", "R", "Rnd"};
      minimums = {3.0, 0.0, 0.0}; break;
    case core::PrimitiveKind::donut:
      values = {primitive.radius, primitive.inner_radius};
      defaults = {120.0, 60.0}; labels = {"OR", "IR"}; break;
    case core::PrimitiveKind::line:
      values = {primitive.width}; defaults = {240.0}; labels = {"L"}; break;
    case core::PrimitiveKind::arrow:
      values = {primitive.width, primitive.height, primitive.thickness,
                primitive.head_length, primitive.corner_radius};
      defaults = {240.0, 140.0, 44.0, 72.0, 0.0};
      labels = {"W", "H", "T", "Head", "Rnd"}; break;
    case core::PrimitiveKind::rectangle:
      values = {primitive.width, primitive.height, primitive.corner_radius};
      defaults = {320.0, 240.0, 0.0}; labels = {"W", "H", "R"}; break;
    case core::PrimitiveKind::capsule:
      values = {primitive.width, primitive.height, primitive.corner_radius};
      defaults = {240.0, 100.0, 50.0}; labels = {"W", "H", "Rnd"}; break;
    case core::PrimitiveKind::cross:
      values = {primitive.width, primitive.height, primitive.thickness,
                primitive.corner_radius};
      defaults = {200.0, 200.0, 64.0, 0.0};
      labels = {"W", "H", "T", "Rnd"}; break;
    case core::PrimitiveKind::tetromino:
      values = {primitive.size, primitive.corner_radius};
      defaults = {80.0, 0.0}; labels = {"Size", "Rnd"}; break;
    case core::PrimitiveKind::spiral:
      values = {primitive.radius, primitive.inner_radius, primitive.sweep_angle};
      defaults = {120.0, 8.0, 1080.0}; labels = {"OR", "IR", "Turns°"};
      minimums = {0.0, 0.0, -7200.0}; break;
    case core::PrimitiveKind::gear:
      values = {primitive.radius, primitive.inner_radius, primitive.hole_radius,
                primitive.corner_radius, static_cast<double>(primitive.point_count)};
      defaults = {120.0, 92.0, 30.0, 0.0, 12.0};
      labels = {"OR", "Root", "Hole", "Rnd", "Teeth"};
      minimums = {0.0, 0.0, 0.0, 0.0, 3.0}; break;
    case core::PrimitiveKind::trapezoid:
      values = {primitive.width, primitive.height, primitive.top_width,
                primitive.corner_radius};
      defaults = {240.0, 140.0, 140.0, 0.0};
      labels = {"W", "H", "Top", "Rnd"}; break;
    case core::PrimitiveKind::parallelogram:
      values = {primitive.width, primitive.height, primitive.skew,
                primitive.corner_radius};
      defaults = {240.0, 140.0, 60.0, 0.0};
      labels = {"W", "H", "Skew", "Rnd"};
      minimums = {0.0, 0.0, -1000000.0, 0.0}; break;
    case core::PrimitiveKind::speech_bubble:
      values = {primitive.width, primitive.height, primitive.corner_radius,
                primitive.skew, primitive.top_width, primitive.start_angle,
                primitive.head_length};
      defaults = {240.0, 150.0, 24.0, -35.0, 60.0, -80.0, 55.0};
      labels = {"W", "H", "Body R", "Base X", "Tail W", "Target X", "Tail L"};
      minimums = {0.0, 0.0, 0.0, -1000000.0, 0.0, -1000000.0, 0.0}; break;
    case core::PrimitiveKind::heart:
      values = {primitive.width, primitive.height, primitive.inner_radius,
                primitive.corner_radius};
      defaults = {220.0, 190.0, 55.0, 12.0};
      labels = {"W", "H", "Notch", "Tip R"}; break;
    case core::PrimitiveKind::cloud:
      values = {primitive.width, primitive.height,
                static_cast<double>(primitive.point_count), primitive.inner_radius,
                primitive.corner_radius, static_cast<double>(primitive.seed)};
      defaults = {260.0, 160.0, 8.0, 0.18, 28.0, 1.0};
      labels = {"W", "H", "Lobes", "Irreg", "Smooth", "Seed"};
      minimums = {0.0, 0.0, 3.0, 0.0, 0.0, 0.0};
      maximums[2] = 1024.0; maximums[3] = 0.75; maximums[5] = 4294967295.0;
      break;
    case core::PrimitiveKind::crescent:
      values = {primitive.radius, primitive.inner_radius, primitive.skew};
      defaults = {120.0, 95.0, 45.0}; labels = {"Outer", "Cutout", "Offset"};
      minimums = {0.0, 0.0, -1000000.0}; break;
    case core::PrimitiveKind::teardrop:
      values = {primitive.width, primitive.height, primitive.skew,
                primitive.corner_radius};
      defaults = {160.0, 240.0, 0.0, 18.0};
      labels = {"W", "H", "Tip X", "Tip R"};
      minimums = {0.0, 0.0, -1000000.0, 0.0}; break;
    case core::PrimitiveKind::grid:
      values = {core::primitive_grid_spacing(primitive).x,
                core::primitive_grid_spacing(primitive).y,
                static_cast<double>(primitive.grid_x_segments),
                static_cast<double>(primitive.grid_y_segments)};
      defaults = {40.0, 40.0, 4.0, 4.0};
      labels = {"X Sp", "Y Sp", "X #", "Y #"};
      minimums = {0.01, 0.01, 0.0, 0.0};
      maximums[2] = maximums[3] = 256.0;
      break;
  }
  for (std::size_t index = 0; index < field_count; ++index) {
    auto* field = static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(
        parameter_widgets_[index]);
    const bool points = ((primitive.kind == core::PrimitiveKind::star ||
                          primitive.kind == core::PrimitiveKind::polygon) && index == 0) ||
        (primitive.kind == core::PrimitiveKind::cloud && index == 2) ||
        (primitive.kind == core::PrimitiveKind::grid && (index == 2 || index == 3));
    const bool seed = primitive.kind == core::PrimitiveKind::cloud && index == 5;
    const bool integral = points || seed || ((primitive.kind == core::PrimitiveKind::rose ||
        primitive.kind == core::PrimitiveKind::maurer_rose) &&
        (index == 1 || index == 2)) || (primitive.kind == core::PrimitiveKind::lissajous &&
        (index == 2 || index == 3)) || (primitive.kind == core::PrimitiveKind::hypocycloid &&
        (index == 1 || index == 2)) || (primitive.kind == core::PrimitiveKind::fractal_curve && index == 2);
    field->setFieldLabel(QString::fromLatin1(labels[index]));
    field->setAccessibleName(QStringLiteral("Primitive canvas parameter %1").arg(index + 1));
    field->setRange(minimums[index], maximums[index]);
    field->setDecimals(integral ? 0 : 3);
    field->setSingleStep(1.0);
    field->setScrubStep(integral ? 1.0 : 0.25);
    field->setDefaultValue(defaults[index]);
    field->setValue(values[index]);
  }
}

void ProductCanvas::report_failure() {
  qCritical("Canvas renderer failed: %s", presenter_.last_error().c_str());
  // A transient failure (device memory exhausted by other apps or a burst of
  // multi-pass effect targets) gets one rebuild, which also frees playback-cache
  // images. A repeat within 10 s, or a lost device initialize() refuses, stops.
  if (!presenter_.healthy() && (!renderer_recovery_.isValid() || renderer_recovery_.elapsed() > 10000)) {
    renderer_recovery_.start();
    QTimer::singleShot(0, this, [this] { initialize(); if (presenter_.healthy()) submit_scene(nullptr, false); });
    return;
  }
  (renderer_stopped ? renderer_stopped : failed_)(QString::fromStdString(presenter_.last_error()));
}

void ProductCanvas::apply_gesture_sample(QPointF point) {
  if (primitive_press_view_) update_primitive_draw(point);
  else if (dragging_) move_to(point);
  else apply_handle_sample(point);
}

void ProductCanvas::append_projected_text_overlay(renderer::CanvasOverlay& overlay) const {
  if (!editor_.session.text_edit() || !text_editor_->isVisible() || !text_editor_->external_visuals()) return;
  const auto origin = mapFromGlobal(text_editor_->viewport()->mapToGlobal(QPoint{}));
  const auto projection = current_projection();
  const auto world = [&](QPointF point) {
    return projection.view_to_world({point.x() + origin.x(), point.y() + origin.y()});
  };
  const auto cursor = text_editor_->textCursor();
  if (text_editor_->selection_highlight_visible() && cursor.hasSelection()) {
    for (const auto& glyph : text_editor_->evaluated_glyphs()) {
      if (glyph.utf16_end <= cursor.selectionStart() || glyph.utf16_start >= cursor.selectionEnd()) continue;
      auto path = glyph.deformed_highlight;
      if (path.isEmpty()) path.addRect(glyph.area);
      for (const auto& polygon : path.toSubpathPolygons()) {
        auto& result = overlay.text_selection_polygons.emplace_back();
        result.reserve(static_cast<std::size_t>(polygon.size()));
        for (const auto& point : polygon) result.push_back(world(point));
      }
    }
  }
  if (text_editor_->caret_visible()) {
    for (const auto& caret : text_editor_->evaluated_carets()) {
      if (caret.utf16_position != cursor.position()) continue;
      const auto line = caret.line.isNull()
          ? QLineF(caret.area.center().x(), caret.area.top(), caret.area.center().x(), caret.area.bottom())
          : caret.line;
      overlay.text_caret = std::array{world(line.p1()), world(line.p2())};
      break;
    }
  }
}

}  // namespace vecto::ui::windows
