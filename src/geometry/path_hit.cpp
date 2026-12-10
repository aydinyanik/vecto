#include "vecto/core/particle_output.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/camera_lens.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <utility>

namespace vecto::core {
namespace {

struct Polyline final {
  std::vector<Point> points;
  bool closed{};
};

using geometry::point_math::cubic_point;

Point quadratic(Point p0, Point p1, Point p2, double t) noexcept {
  const double u = 1.0 - t;
  return {u * u * p0.x + 2.0 * u * t * p1.x + t * t * p2.x,
          u * u * p0.y + 2.0 * u * t * p1.y + t * t * p2.y};
}

std::vector<Polyline> flatten(const CanonicalPath& path) {
  std::vector<Polyline> result;
  Point current{};
  Point start{};
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        result.push_back({{element.points[0]}, false});
        current = start = element.points[0];
        break;
      case PathVerb::line:
        if (result.empty()) result.push_back({{current}, false});
        current = element.points[0]; result.back().points.push_back(current);
        break;
      case PathVerb::quadratic: {
        if (result.empty()) result.push_back({{current}, false});
        const Point origin = current;
        for (int step = 1; step <= 24; ++step)
          result.back().points.push_back(quadratic(origin, element.points[0],
                                                   element.points[1], step / 24.0));
        current = element.points[1];
        break;
      }
      case PathVerb::cubic: {
        if (result.empty()) result.push_back({{current}, false});
        const Point origin = current;
        for (int step = 1; step <= 32; ++step)
          result.back().points.push_back(cubic_point(origin, element.points[0], element.points[1],
                                                     element.points[2], step / 32.0));
        current = element.points[2];
        break;
      }
      case PathVerb::close:
        if (!result.empty()) {
          if (result.back().points.empty() || result.back().points.back() != start)
            result.back().points.push_back(start);
          result.back().closed = true;
          current = start;
        }
        break;
    }
  }
  return result;
}

double squared_distance(Point a, Point b) noexcept {
  const double x = a.x - b.x;
  const double y = a.y - b.y;
  return x * x + y * y;
}

double segment_distance(Point point, Point a, Point b, StrokeCap cap,
                        bool endpoint_a, bool endpoint_b,
                        double cap_extension) noexcept {
  const double dx = b.x - a.x;
  const double dy = b.y - a.y;
  const double length2 = dx * dx + dy * dy;
  if (length2 <= std::numeric_limits<double>::epsilon())
    return std::sqrt(squared_distance(point, a));
  double low = 0.0;
  double high = 1.0;
  if (cap == StrokeCap::square) {
    const double length = std::sqrt(length2);
    if (endpoint_a) low = -cap_extension / length;
    if (endpoint_b) high = 1.0 + cap_extension / length;
  }
  const double t = std::clamp(((point.x - a.x) * dx + (point.y - a.y) * dy) / length2,
                              low, high);
  return std::sqrt(squared_distance(point, {a.x + t * dx, a.y + t * dy}));
}

bool point_in_stroke_coverage(
    const EvaluatedAppearanceEntry& entry, const CanonicalPath& path,
    Point point, double tolerance) {
  double maximum = 1.0;
  for (const auto& knot : entry.stroke_width_profile)
    maximum = std::max({maximum, knot.left, knot.right});
  for (const auto& modulation : entry.stroke_width_modulations)
    maximum *= modulation->maximum;
  // Reject distant candidates before expansion. This bound never decides a hit;
  // the local profile below still owns selection. Two half-widths cover caps too.
  const double margin = entry.stroke_width * maximum * (1 + entry.brush_scatter) + tolerance;
  const auto bounds = entry.brush_coverage ? entry.brush_coverage->bounds : path.bounds;
  if (point.x < bounds.x - margin || point.y < bounds.y - margin ||
      point.x > bounds.x + bounds.width + margin ||
      point.y > bounds.y + bounds.height + margin) return false;
  if (entry.stroke_alignment != StrokeAlignment::center) {
    const bool inside = point_in_path(path, point);
    if (inside != (entry.stroke_alignment == StrokeAlignment::inside)) return false;
  }
  const auto fallback = entry.path_length_table ? geometry::ArcLengthTable{}
      : geometry::build_arc_length_table(path, EvaluationQuality::interactive);
  const auto& table = entry.path_length_table ? *entry.path_length_table : fallback;
  // Use the renderer's owner-local coverage, refining when the pick tolerance
  // represents a zoomed-in view.
  const double scale = tolerance > 0.0 ? std::max(1.0, 1.0 / tolerance) : 1.0;
  const auto hit = [&](const auto& contours,bool even_odd) {
    int winding{};
    for(const auto& contour:contours) for (std::size_t edge = 0; edge < contour.size(); ++edge) {
      const auto a = contour[edge];
      const auto b = contour[(edge + 1U) % contour.size()];
      if (segment_distance(point, a, b, StrokeCap::butt, false, false, 0.0) <= tolerance)
        return true;
      if ((a.y > point.y) == (b.y > point.y)) continue;
      const double crossing = a.x + (point.y - a.y) * (b.x - a.x) / (b.y - a.y);
      if (crossing > point.x) winding += b.y > a.y ? 1 : -1;
    }
    return even_odd ? (std::abs(winding)%2)!=0 : winding!=0;
  };
  if (entry.brush_coverage) {
    for (const auto& mark : entry.brush_coverage->marks) if (mark.opacity > 0 && (!mark.color || mark.color->alpha>0))
      if (hit(mark.contours,mark.even_odd)) return true;
  } else if (hit(geometry::variable_width_stroke_coverage(entry,table,scale),false)) return true;
  return false;
}

// Conservative reject for point queries: true only when `point` lies farther
// than `margin` outside the control-point hull bounds, which contain every
// flattened vertex. A relative epsilon absorbs curve-evaluation rounding.
bool outside_control_bounds(const CanonicalPath& path, Point point, double margin) noexcept {
  double min_x = std::numeric_limits<double>::infinity(), min_y = min_x;
  double max_x = -min_x, max_y = -min_x;
  const auto include = [&](Point p) noexcept {
    min_x = std::min(min_x, p.x); min_y = std::min(min_y, p.y);
    max_x = std::max(max_x, p.x); max_y = std::max(max_y, p.y);
  };
  // flatten() starts at the origin when the path does not open with a move.
  if (path.elements.empty() || path.elements.front().verb != PathVerb::move) include({});
  for (const auto& element : path.elements) {
    const std::size_t count = element.verb == PathVerb::close ? 0U
        : element.verb == PathVerb::quadratic ? 2U
        : element.verb == PathVerb::cubic ? 3U : 1U;
    for (std::size_t index = 0; index < count; ++index) include(element.points[index]);
  }
  if (!(min_x <= max_x && min_y <= max_y)) return false;
  const double slack = margin + 1e-9 * (1.0 + std::max({std::abs(min_x), std::abs(min_y),
                                                        std::abs(max_x), std::abs(max_y)}));
  return point.x < min_x - slack || point.y < min_y - slack ||
         point.x > max_x + slack || point.y > max_y + slack;
}

}  // namespace

// Containment streams the exact polyline flatten() builds, without allocating it:
// the same points in the same order, so the same edges. Each contour's crossings
// are kept aside until the contour ends, when its closed flag and point count
// decide whether it counts, and its closing edge (last to first point) is added.
bool point_in_path(const CanonicalPath& path, Point local, bool close_open) noexcept {
  if (outside_control_bounds(path, local, 0.0)) return false;
  int winding = 0;
  bool parity = false;
  struct Contour {
    Point first{};
    Point last{};
    std::size_t count{};
    bool closed{};
    bool parity{};
    int winding{};
  };
  std::optional<Contour> contour;
  const auto cross = [&](Point a, Point b) noexcept {
    if ((a.y > local.y) == (b.y > local.y)) return;
    const double crossing = a.x + (local.y - a.y) * (b.x - a.x) / (b.y - a.y);
    if (crossing <= local.x) return;
    contour->parity = !contour->parity;
    contour->winding += b.y > a.y ? 1 : -1;
  };
  const auto finish = [&]() noexcept {
    if (!contour) return;
    if ((contour->closed || close_open) && contour->count >= 3) {
      cross(contour->last, contour->first);
      parity = parity != contour->parity;
      winding += contour->winding;
    }
    contour.reset();
  };
  const auto begin = [&](Point point) noexcept {
    finish();
    contour = Contour{point, point, 1U, false, false, 0};
  };
  const auto add = [&](Point point) noexcept {
    cross(contour->last, point);
    contour->last = point;
    ++contour->count;
  };
  Point current{};
  Point start{};
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        begin(element.points[0]);
        current = start = element.points[0];
        break;
      case PathVerb::line:
        if (!contour) begin(current);
        current = element.points[0];
        add(current);
        break;
      case PathVerb::quadratic: {
        if (!contour) begin(current);
        const Point origin = current;
        for (int step = 1; step <= 24; ++step)
          add(quadratic(origin, element.points[0], element.points[1], step / 24.0));
        current = element.points[1];
        break;
      }
      case PathVerb::cubic: {
        if (!contour) begin(current);
        const Point origin = current;
        for (int step = 1; step <= 32; ++step)
          add(cubic_point(origin, element.points[0], element.points[1], element.points[2], step / 32.0));
        current = element.points[2];
        break;
      }
      case PathVerb::close:
        if (contour) {
          if (contour->last != start) add(start);
          contour->closed = true;
          current = start;
        }
        break;
    }
  }
  finish();
  return path.fill_rule == FillRule::even_odd ? parity : winding != 0;
}

bool point_on_stroke(const CanonicalPath& path, Point local, double width,
                     StrokeCap cap, double tolerance) noexcept {
  if (width <= 0.0 || tolerance < 0.0) return false;
  const double half = width * 0.5 + tolerance;
  // Square caps extend endpoints by `half`, so a hit lies within 2 * half.
  if (outside_control_bounds(path, local, 2.0 * half)) return false;
  for (const auto& contour : flatten(path)) {
    for (std::size_t index = 1; index < contour.points.size(); ++index) {
      const bool first = !contour.closed && index == 1;
      const bool last = !contour.closed && index + 1 == contour.points.size();
      if (segment_distance(local, contour.points[index - 1], contour.points[index], cap,
                           first, last, half) <= half) return true;
    }
    if (!contour.closed && cap == StrokeCap::round && !contour.points.empty()) {
      if (squared_distance(local, contour.points.front()) <= half * half ||
          squared_distance(local, contour.points.back()) <= half * half) return true;
    }
  }
  return false;
}

namespace {
bool hit_appearance_stroke(const EvaluatedAppearanceEntry& entry, const CanonicalPath& path,
                           Point point, double tolerance) noexcept {
  if (entry.perspective_stroke) {
    const auto& projection = *entry.perspective_stroke;
    const auto inverse = projection.source_to_output.inverted();
    const auto source = inverse ? inverse->map(point) : std::nullopt;
    if (!source || !projection.source_to_output.in_front(*source)) return false;
    const auto x = inverse->differential(point, {tolerance, 0});
    const auto y = inverse->differential(point, {0, tolerance});
    if (!x || !y) return false;
    return hit_appearance_stroke(*projection.source, *projection.path, *source,
        std::max(std::hypot(x->x, x->y), std::hypot(y->x, y->y)));
  }
  if (entry.brush_family != BrushFamily::none || geometry::uses_variable_width_stroke(entry))
    return point_in_stroke_coverage(entry, path, point, tolerance);
  if (entry.stroke_alignment == StrokeAlignment::center)
    return point_on_stroke(path, point, entry.stroke_width, entry.stroke_cap, tolerance);
  // Like the renderer, an aligned stroke is twice as wide and clipped to one side
  // of the path's fill, which closes open contours.
  const bool inside = point_in_path(path, point, true);
  if (inside != (entry.stroke_alignment == StrokeAlignment::inside)) return false;
  return point_on_stroke(path, point, entry.stroke_width * 2.0, entry.stroke_cap, tolerance);
}
// The item's own geometry at a world point (its clips already passed).
bool hit_item_geometry(const DrawItem& item, Point world, double view_tolerance) noexcept {
  if (item.path && path_has_only_points(*item.path)) {
    const auto tolerance = std::max(0.0, view_tolerance);
    return std::ranges::any_of(item.path->elements, [&](const auto& element) {
      return squared_distance(transform_point(item.world_matrix, element.points[0]), world) <= tolerance * tolerance;
    });
  }
  const auto local = inverse(item.world_matrix);
  if (!local) return false;
  const Point point = transform_point(*local, world);
  // The public tolerance is in world/view-derived units. Convert it explicitly
  // through the inverse linear map; the largest basis length is conservative
  // for rotated and non-uniformly scaled owners.
  const double local_tolerance = view_tolerance * std::max(
      std::hypot(local->a, local->b), std::hypot(local->c, local->d));
  // An area-text frame is authoritative selectable geometry even where it has
  // no glyph outlines. Its evaluated clip path follows modifier deformation,
  // so use that path rather than reducing selection to an axis-aligned bound.
  if (item.text_layout && item.local_clip_path &&
      point_in_path(*item.local_clip_path, point)) return true;
  // Rasters and artboard placements have selectable frames independent of vector
  // Fill/Stroke, including transparent areas and unloaded image placeholders.
  if (!item.image_key.empty() || item.paint_raster || item.composition_input) {
    if ((item.perspective_source_to_world || item.raster_warp) && item.path) return point_in_path(*item.path, point);
    const auto inside = [&](Rect bounds) {
      return point.x >= bounds.x && point.y >= bounds.y &&
          point.x <= bounds.x + bounds.width && point.y <= bounds.y + bounds.height;
    };
    if (item.local_clip_path && !point_in_path(*item.local_clip_path, point)) return false;
    if (item.local_clip && !inside(*item.local_clip)) return false;
    return inside(item.local_bounds);
  }
  if (item.appearance_resolved) {
    for (const auto& style : item.style_program) for (const auto& entry : style.entries)
      if ((entry.brush_family != BrushFamily::none || entry.perspective_stroke) && entry.opacity > 0 &&
          hit_appearance_stroke(entry, *item.path, point, local_tolerance)) return true;
    for (auto entry = item.appearance_program.rbegin();
         entry != item.appearance_program.rend(); ++entry) {
      if (entry->kind == AppearanceEntryKind::stroke) {
        if (hit_appearance_stroke(*entry, *item.path, point, local_tolerance)) return true;
      } else if (point_in_path(*item.path, point)) {
        return true;
      }
    }
    return false;
  }
  if (item.role == DrawRole::stroke && item.stroke)
    return point_on_stroke(*item.path, point, item.stroke->width, item.stroke->cap,
                           local_tolerance);
  return item.path && point_in_path(*item.path, point);
}

// Corner Pin FX move the item's pixels (owner-local warps, in paint order). `source`: the world
// point whose geometry shows at `world` (none where the pins show none of it); `input_visible`: a
// pin below full opacity also leaves its input where it was.
struct PinnedPoint final { bool pinned{}; std::optional<Point> source; bool input_visible{}; };
bool is_pin(const EvaluatedEffect& fx) noexcept {
  return fx.type == EffectType::corner_pin && fx.enabled && has_effect_opacity(fx);
}
PinnedPoint corner_pinned(const DrawItem& item, Point world, bool beyond_input = false) noexcept {
  PinnedPoint result;
  // The common case (no pin) costs one scan of the item's effects, never an inverse.
  if (std::ranges::none_of(item.style_program, [](const auto& style) { return std::ranges::any_of(style.effects, is_pin); }))
    return result;
  const auto to_local = inverse(item.world_matrix);
  if (!to_local) return result;
  std::optional<Point> local = transform_point(*to_local, world);
  for (auto style = item.style_program.rbegin(); style != item.style_program.rend(); ++style)
    for (auto fx = style->effects.rbegin(); fx != style->effects.rend() && local; ++fx) {
      if (!is_pin(*fx)) continue;
      result.pinned = true;
      result.input_visible = result.input_visible || fx->opacity < 1.0;
      local = corner_pin_source_point(*fx, *local, beyond_input);
    }
  if (result.pinned && local) result.source = transform_point(item.world_matrix, *local);
  return result;
}
// A 3-D card's flat source point back on the canvas (spatial_unproject's inverse).
std::optional<Point> spatial_project(const DrawItem& item, Point source) noexcept {
  if (!item.spatial_card) return source;
  const auto& card = *item.spatial_card;
  const auto output = card.source_world_to_output_world.map(source);
  if (!output || !card.lens) return output;
  return card.lens->distort(*output);
}
// A pick tolerance carried through the pins: the larger image of a tolerance step along either axis
// (the local Jacobian), so anisotropic and perspective warps keep the tolerance in both directions.
template<class Unpin> double pinned_tolerance(const Unpin& unpin, Point world, Point source, double tolerance) {
  if (!(tolerance > 0)) return tolerance;
  double reach{};
  bool mapped{};
  for (const Point step : {Point{tolerance, 0}, Point{0, tolerance}})
    if (const auto at = unpin(Point{world.x + step.x, world.y + step.y})) {
      reach = std::max(reach, std::hypot(at->x - source.x, at->y - source.y));
      mapped = true;
    }
  return mapped ? reach : tolerance;
}
// The FX groups' pins of item chain `scopes` (outer scope first, each stack's last effect first).
std::optional<Point> unpin_scopes(const EvaluatedScene& scene, std::span<const std::size_t> scopes, Point world,
                                  bool beyond_input, bool* input_visible) noexcept {
  std::optional<Point> source = world;
  for (const auto index : scopes) {
    if (index >= scene.paint_scopes.size()) return std::nullopt;
    const auto& filters = scene.paint_scopes[index].filters;
    for (auto style = filters.rbegin(); style != filters.rend(); ++style)
      for (auto fx = style->effects.rbegin(); fx != style->effects.rend() && source; ++fx) {
        if (!is_pin(*fx)) continue;
        if (input_visible) *input_visible = *input_visible || fx->opacity < 1.0;
        source = corner_pin_source_point(*fx, *source, beyond_input);
      }
  }
  return source;
}
// `item`'s index in `scene`, none when it is not one of its items.
std::optional<std::size_t> scene_index(const EvaluatedScene& scene, const DrawItem& item) noexcept {
  if (scene.items.empty()) return std::nullopt;
  const DrawItem* first = &*std::as_const(scene.items).begin();
  const std::less<const DrawItem*> before;
  if (before(&item, first) || !before(&item, first + scene.items.size())) return std::nullopt;
  return static_cast<std::size_t>(&item - first);
}
// The chain of FX-group pins over `item`; empty when it is not an item of `scene` or nothing pins it.
std::span<const std::size_t> scene_pin_scopes(const EvaluatedScene& scene, const SceneCornerPins& pins,
                                              const DrawItem& item) noexcept {
  if (pins.empty()) return {};
  const auto index = scene_index(scene, item);
  return index ? pins.scopes(*index) : std::span<const std::size_t>{};
}
bool has_own_pin(const DrawItem& item) noexcept {
  return std::ranges::any_of(item.style_program, [](const auto& style) { return std::ranges::any_of(style.effects, is_pin); });
}
} // namespace

SceneCornerPins::SceneCornerPins(const EvaluatedScene& scene) {
  // Particle members may carry their own pins: a batch counts as pinned.
  own_ = std::ranges::any_of(std::as_const(scene.items), [](const DrawItem& item) {
    return item.particle_batch || has_own_pin(item);
  });
  const auto& scopes = scene.paint_scopes;
  std::vector<std::size_t> pinned;
  for (std::size_t index = 0; index < scopes.size(); ++index)
    if (scopes[index].end > scopes[index].begin &&
        std::ranges::any_of(scopes[index].filters, [](const auto& style) {
          return std::ranges::any_of(style.effects, is_pin);
        }))
      pinned.push_back(index);
  if (pinned.empty()) return;
  // Sweep the pinned scopes' item boundaries; between two of them one chain (scene order) applies.
  std::vector<std::size_t> bounds, starts = pinned, ends = pinned, active;
  for (const auto index : pinned) { bounds.push_back(scopes[index].begin); bounds.push_back(scopes[index].end); }
  std::ranges::sort(bounds);
  bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());
  std::ranges::sort(starts, {}, [&](std::size_t index) { return scopes[index].begin; });
  std::ranges::sort(ends, {}, [&](std::size_t index) { return scopes[index].end; });
  std::size_t started{}, ended{};
  for (std::size_t k = 0; k + 1 < bounds.size(); ++k) {
    const auto at = bounds[k];
    for (; ended < ends.size() && scopes[ends[ended]].end <= at; ++ended)
      if (const auto found = std::ranges::find(active, ends[ended]); found != active.end()) active.erase(found);
    for (; started < starts.size() && scopes[starts[started]].begin <= at; ++started)
      if (scopes[starts[started]].end > at) active.insert(std::ranges::upper_bound(active, starts[started]), starts[started]);
    if (active.empty()) continue;
    runs_.push_back({at, bounds[k + 1], chains_.size(), active.size()});
    chains_.insert(chains_.end(), active.begin(), active.end());
  }
}

std::span<const std::size_t> SceneCornerPins::scopes(std::size_t index) const noexcept {
  const auto run = std::ranges::upper_bound(runs_, index, {}, &Run::begin);
  if (run == runs_.begin() || index >= std::prev(run)->end) return {};
  return {chains_.data() + std::prev(run)->first, std::prev(run)->count};
}

std::optional<Point> pick_draw_item(const DrawItem& item, Point world, double view_tolerance) noexcept {
  if (item.particle_batch) {
    // Topmost member first; each instance's template bounds reject cheaply.
    const auto& batch = *item.particle_batch;
    const double slack = std::max(0.0, view_tolerance);
    for (auto instance = batch.instances.rbegin(); instance != batch.instances.rend(); ++instance) {
      const auto& source = batch.templates[instance->template_index];
      const auto bounds = transformed_bounds(source.visual_bounds, instance->placement);
      if (world.x < bounds.x - slack || world.y < bounds.y - slack ||
          world.x > bounds.x + bounds.width + slack || world.y > bounds.y + bounds.height + slack) continue;
      for (auto member = source.artwork->rbegin(); member != source.artwork->rend(); ++member)
        if (auto hit = pick_draw_item(particle_instance_item(item, *instance, *member), world, view_tolerance)) return hit;
    }
    return std::nullopt;
  }
  const Point canvas = world;
  if (item.spatial_card) {
    const auto source=spatial_unproject(item,world);
    if (!source) return std::nullopt;
    const auto offset=spatial_unproject(item,{world.x+view_tolerance,world.y+view_tolerance});
    if (offset) view_tolerance=std::hypot(offset->x-source->x,offset->y-source->y);
    world=*source;
  }
  for (const auto& scope : item.composite_scopes) if (scope.clip) {
    const auto inv = inverse(scope.clip_to_world);
    if (!inv) return std::nullopt;
    const auto point = transform_point(*inv, world); const auto r = *scope.clip;
    if (point.x < r.x || point.y < r.y || point.x > r.x + r.width || point.y > r.y + r.height) return std::nullopt;
  }
  for (const auto& scope : item.composite_scopes) if (scope.shape_clip) {
    const bool inside = std::ranges::any_of(scope.shape_clip->paths, [&](const auto& clip) {
      const auto inv = inverse(compose(scope.clip_to_world, clip.to_clip));
      return inv && clip.path && point_in_path(*clip.path, transform_point(*inv, world), true);
    });
    if (!inside) return std::nullopt;
  }
  const auto pin = corner_pinned(item, world);
  if (!pin.pinned) return hit_item_geometry(item, world, view_tolerance) ? std::optional{canvas} : std::nullopt;
  // Clicks hit pinned artwork where it shows, at a tolerance carried through the warp.
  if (pin.source) {
    const auto reach = pinned_tolerance([&](Point at) { return corner_pinned(item, at).source; },
                                        world, *pin.source, view_tolerance);
    if (hit_item_geometry(item, *pin.source, reach)) return spatial_project(item, *pin.source).value_or(canvas);
  }
  if (pin.input_visible && hit_item_geometry(item, world, view_tolerance)) return canvas;
  return std::nullopt;
}

namespace {
// An item of a scene without any pin (SceneCornerPins::any; so no particle batch): the plain test.
bool hit_unpinned(const DrawItem& item, Point world, double view_tolerance) noexcept {
  if (item.spatial_card) {
    const auto source=spatial_unproject(item,world);
    if (!source) return false;
    const auto offset=spatial_unproject(item,{world.x+view_tolerance,world.y+view_tolerance});
    if (offset) view_tolerance=std::hypot(offset->x-source->x,offset->y-source->y);
    world=*source;
  }
  for (const auto& scope : item.composite_scopes) if (scope.clip) {
    const auto inv = inverse(scope.clip_to_world);
    if (!inv) return false;
    const auto point = transform_point(*inv, world); const auto r = *scope.clip;
    if (point.x < r.x || point.y < r.y || point.x > r.x + r.width || point.y > r.y + r.height) return false;
  }
  for (const auto& scope : item.composite_scopes) if (scope.shape_clip) {
    const bool inside = std::ranges::any_of(scope.shape_clip->paths, [&](const auto& clip) {
      const auto inv = inverse(compose(scope.clip_to_world, clip.to_clip));
      return inv && clip.path && point_in_path(*clip.path, transform_point(*inv, world), true);
    });
    if (!inside) return false;
  }
  return hit_item_geometry(item, world, view_tolerance);
}
}  // namespace

bool hit_test_draw_item(const DrawItem& item, Point world, double view_tolerance) noexcept {
  return pick_draw_item(item, world, view_tolerance).has_value();
}

std::optional<Point> pick_scene_item(const EvaluatedScene& scene, const SceneCornerPins& pins, const DrawItem& item,
                                     Point world, double view_tolerance) noexcept {
  // Nothing in the scene pinned (the common case): no pin work per candidate at all.
  if (!pins.any() && scene_index(scene, item))
    return hit_unpinned(item, world, view_tolerance) ? std::optional{world} : std::nullopt;
  const auto scopes = scene_pin_scopes(scene, pins, item);
  if (scopes.empty()) return pick_draw_item(item, world, view_tolerance);
  bool input_visible{};
  if (const auto source = unpin_scopes(scene, scopes, world, false, &input_visible)) {
    const auto reach = pinned_tolerance([&](Point at) { return unpin_scopes(scene, scopes, at, false, nullptr); },
                                        world, *source, view_tolerance);
    if (auto hit = pick_draw_item(item, *source, reach)) return hit;
  }
  return input_visible ? pick_draw_item(item, world, view_tolerance) : std::nullopt;
}

namespace {
// The item's own pins after its FX groups' (`source`, canvas space), beyond the pinned area too.
std::optional<Point> unpin_item(const DrawItem& item, std::optional<Point> source) noexcept {
  if (!source || item.particle_batch || item.style_program.empty()) return source;  // members keep their own pins
  Point at = *source;
  if (item.spatial_card) {
    const auto flat = spatial_unproject(item, at);
    if (!flat) return std::nullopt;
    at = *flat;
  }
  const auto pin = corner_pinned(item, at, true);
  if (!pin.pinned) return source;
  return pin.source ? spatial_project(item, *pin.source) : std::nullopt;
}
}  // namespace

bool hit_scene_item(const EvaluatedScene& scene, const SceneCornerPins& pins, const DrawItem& item, Point world,
                    double view_tolerance) noexcept {
  if (!pins.any() && scene_index(scene, item)) return hit_unpinned(item, world, view_tolerance);
  return pick_scene_item(scene, pins, item, world, view_tolerance).has_value();
}

std::optional<Point> unpin_scene_point(const EvaluatedScene& scene, const SceneCornerPins& pins, const DrawItem& item,
                                       Point world) noexcept {
  return unpin_item(item, unpin_scopes(scene, scene_pin_scopes(scene, pins, item), world, true, nullptr));
}

struct CornerPinChain::Pins final {
  std::vector<EvaluatedEffect> scopes;  // the FX groups' pins in unpin order (world space)
  DrawItem item;                        // the item's world matrix, style program and 3-D card
};

CornerPinChain corner_pin_chain(const EvaluatedScene& scene, const SceneCornerPins& pins, const DrawItem& item) {
  CornerPinChain chain;
  auto captured = std::make_shared<CornerPinChain::Pins>();
  for (const auto index : scene_pin_scopes(scene, pins, item))
    if (index < scene.paint_scopes.size())
      for (auto style = scene.paint_scopes[index].filters.rbegin(); style != scene.paint_scopes[index].filters.rend(); ++style)
        for (auto fx = style->effects.rbegin(); fx != style->effects.rend(); ++fx)
          if (is_pin(*fx)) captured->scopes.push_back(*fx);
  const bool own = !item.particle_batch &&
      std::ranges::any_of(item.style_program, [](const auto& style) { return std::ranges::any_of(style.effects, is_pin); });
  if (captured->scopes.empty() && !own) return chain;
  if (own) {
    captured->item.world_matrix = item.world_matrix;
    captured->item.style_program = item.style_program;
    captured->item.spatial_card = item.spatial_card;
  }
  chain.pins_ = std::move(captured);
  return chain;
}

std::optional<Point> CornerPinChain::unpin(Point world) const noexcept {
  if (!pins_) return world;
  std::optional<Point> source = world;
  for (auto fx = pins_->scopes.begin(); fx != pins_->scopes.end() && source; ++fx)
    source = corner_pin_source_point(*fx, *source, true);
  return unpin_item(pins_->item, source);
}

// `world`: a pick point (pick_scene_item / pick_draw_item), the item's pins already undone.
const EvaluatedAppearanceEntry* hit_appearance_entry(const DrawItem& item, Point world,
                                                     double view_tolerance) noexcept {
  if (!item.appearance_resolved || !item.path) return nullptr;
  if (item.spatial_card) {
    const auto source=spatial_unproject(item,world); if (!source) return nullptr; world=*source;
  }
  const auto local = inverse(item.world_matrix);
  if (!local) return nullptr;
  const Point point = transform_point(*local, world);
  const double local_tolerance = view_tolerance * std::max(
      std::hypot(local->a, local->b), std::hypot(local->c, local->d));
  for (auto entry = item.appearance_program.rbegin(); entry != item.appearance_program.rend(); ++entry) {
    if (entry->kind == AppearanceEntryKind::stroke
            ? hit_appearance_stroke(*entry, *item.path, point, local_tolerance)
            : point_in_path(*item.path, point))
      return &*entry;
  }
  return nullptr;
}
}  // namespace vecto::core
