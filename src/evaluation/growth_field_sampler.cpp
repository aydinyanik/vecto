#include "growth_field_sampler.hpp"

#include "curve_reference.hpp"
#include "curvature_field_sampler.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/evaluated_input.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/speed_integral.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <list>
#include <mutex>
#include <optional>
#include <string>

namespace vecto::core {
namespace {

constexpr std::size_t kSolveInputCacheEntries = 16;

void include_rect(std::optional<Rect>& bounds, const Rect& rect) {
  if (!bounds) {
    bounds = rect;
    return;
  }
  const double left = std::min(bounds->x, rect.x), top = std::min(bounds->y, rect.y);
  const double right = std::max(bounds->x + bounds->width, rect.x + rect.width);
  const double bottom = std::max(bounds->y + bounds->height, rect.y + rect.height);
  bounds = Rect{left, top, right - left, bottom - top};
}

Rect transformed_bounds(AffineTransform matrix, const Rect& rect) {
  const std::array corners{Point{rect.x, rect.y}, Point{rect.x + rect.width, rect.y},
      Point{rect.x, rect.y + rect.height}, Point{rect.x + rect.width, rect.y + rect.height}};
  std::optional<Rect> result;
  for (const auto& corner : corners) {
    const auto point = transform_point(matrix, corner);
    include_rect(result, {point.x, point.y, 0, 0});
  }
  return *result;
}

// Solve settings are static unless Re-solve Every Frame is on: they come from the authored
// base, so a stale key on one never restarts the map. Time and Look stay frame-sampled.
GrowthFieldSettings solve_settings(const EvalContext& eval, const FieldIntent& sampled) {
  if (sampled.growth.resolve_every_frame || !eval.authored) return sampled.growth;
  const auto* authored = eval.authored->find_field(sampled.id);
  return authored ? authored->growth : sampled.growth;
}

std::optional<AffineTransform> primary_world(const Document& document, const FieldIntent& field) {
  if (field.image_reference)
    if (const auto world = document.world_matrix(*field.image_reference)) return *world;
  for (const auto& source : field.growth_sources)
    if (const auto world = document.world_matrix(source)) return *world;
  return std::nullopt;
}

// A recapture of an unchanged source keeps the scene it already has, so an edit elsewhere never
// restarts the map. The generation enters the solve key: it moves only when the render differs.
struct RetainedScene final {
  Uuid field, source;
  std::shared_ptr<const EvaluatedScene> scene;
  std::uint64_t generation{};
};

RetainedScene retained_scene(const Uuid& field, const Uuid& source, std::shared_ptr<const EvaluatedScene> scene) {
  static std::mutex mutex;
  static std::list<RetainedScene> retained;
  static std::uint64_t generations{};
  const std::scoped_lock lock(mutex);
  const auto found = std::ranges::find_if(retained, [&](const RetainedScene& entry) {
    return entry.field == field && entry.source == source && same_reference_scene(*entry.scene, *scene);
  });
  if (found != retained.end()) {
    retained.splice(retained.begin(), retained, found);
    return retained.front();
  }
  retained.push_front({field, source, std::move(scene), ++generations});
  if (retained.size() > kSolveInputCacheEntries) retained.pop_back();
  return retained.front();
}

std::optional<Rect> rendered_extent(const EvaluatedScene& scene) {
  std::optional<Rect> extent;
  const auto add = [&](const Rect& rect) {
    if (rect.width > 0 && rect.height > 0) include_rect(extent, rect);
  };
  for (const auto& item : scene.items)
    if (item.paint_visible) add(item.visual_bounds);
  for (const auto& scope : scene.paint_scopes) add(scope.visual_bounds);
  return extent;
}

// A start point outside the artwork would be walled off with nothing to grow into, so
// it moves to the nearest outline point. The outline is read at its control points,
// close enough for a start point; this runs once per solve input.
Point snapped_seed(const std::vector<std::shared_ptr<const CanonicalPath>>& regions, Point seed) {
  bool inside = false;
  double nearest = std::numeric_limits<double>::infinity();
  Point best = seed;
  for (const auto& region : regions) {
    Point previous{}, start{};
    bool even_odd = false;
    bool active = false;
    const auto segment = [&](Point a, Point b) {
      if ((a.y > seed.y) != (b.y > seed.y) && seed.x < a.x + (seed.y - a.y) / (b.y - a.y) * (b.x - a.x))
        even_odd = !even_odd;
      const double dx = b.x - seed.x, dy = b.y - seed.y;
      if (const double d = dx * dx + dy * dy; d < nearest) {
        nearest = d;
        best = b;
      }
    };
    for (const auto& element : region->elements) {
      if (element.verb == PathVerb::move) {
        if (active) segment(previous, start);
        previous = start = element.points[0];
        active = true;
      } else if (element.verb == PathVerb::close && active) {
        segment(previous, start);
        previous = start;
      } else if (active) {
        const auto count = element.verb == PathVerb::line ? 1 : element.verb == PathVerb::quadratic ? 2 : 3;
        for (int i = 0; i < count; ++i) {
          segment(previous, element.points[i]);
          previous = element.points[i];
        }
      }
    }
    if (active) segment(previous, start);
    inside = inside || even_odd;
  }
  return inside || regions.empty() ? seed : best;
}

// A bridge is never drawn, so it may be hidden or have no fill or stroke, which leaves it
// without evaluated geometry. Then its own authored path is read directly.
std::shared_ptr<const CanonicalPath> bridge_path(const EvalContext& eval, const Document& document, const Uuid& id) {
  if (auto evaluated = evaluated_curve_reference(eval, document, id, AffineTransform{}, eval.quality)) return evaluated;
  const auto world = document.world_matrix(id);
  if (!world) return {};
  if (const auto* path = document.find_path(id))
    return transform_canonical_path(std::make_shared<const CanonicalPath>(make_editable_path(*path)), *world);
  if (const auto* primitive = document.find_primitive(id))
    return transform_canonical_path(std::make_shared<const CanonicalPath>(make_primitive_path(*primitive)), *world);
  return {};
}

std::shared_ptr<const GrowthSolveInput> capture_input(const EvalContext& eval, const Document& document,
    const FieldIntent& field, const GrowthFieldSettings& settings) {
  auto input = std::make_shared<GrowthSolveInput>();
  input->settings = settings;
  std::optional<Rect> bounds;
  ContentHasher hasher;
  hasher << std::string_view("growth-solve-1");

  const bool pre_fx = settings.source_stage == GrowthSourceStage::pre_fx;
  const auto add_rendered = [&](const Uuid& source) {
    if (!eval.rendered_sources) return false;
    std::string error;
    auto scene = eval.rendered_sources(document, {source, field.id, eval.frame_of(document), pre_fx}, error);
    if (!scene) {
      eval.warn("Growth Field: a source could not be rendered: " + error);
      return false;
    }
    // A source that renders nothing is still read: it just adds no artwork.
    if (const auto extent = rendered_extent(*scene)) {
      auto retained = retained_scene(field.id, source, std::move(scene));
      input->source_scenes.push_back(std::move(retained.scene));
      include_rect(bounds, *extent);
      hasher << source.text() << static_cast<double>(retained.generation);
    }
    return true;
  };

  // Start points snap to the outlines whichever way their artwork reaches the solve.
  std::vector<std::shared_ptr<const CanonicalPath>> outlines;
  const auto roots = curvature_roots(document, field.growth_sources, field.id);
  for (const auto& root : roots) {
    const auto regions = evaluated_region_references(eval, document, root, eval.quality);
    if (regions) outlines.insert(outlines.end(), regions->begin(), regions->end());
    const bool has_regions = regions && std::ranges::any_of(*regions, [](const auto& path) { return path != nullptr; });
    // Pre-FX vector artwork solves from its exact regions; only artwork without any is rendered.
    if ((!pre_fx || !has_regions) && add_rendered(root)) continue;
    if (!regions) {
      eval.warn("Growth Field: a source is unavailable or contains a dependency cycle");
      continue;
    }
    for (const auto& path : *regions) {
      if (!path) continue;
      input->regions.push_back(path);
      include_rect(bounds, path->bounds);
      hasher << path_fingerprint(*path);
    }
  }
  const auto* source_image = field.image_reference ? document.raster.find_image(*field.image_reference) : nullptr;
  // A placed Image's Pre-FX input is exactly its pixels, which also stand in if it cannot be
  // rendered. Everything else is read as it renders.
  const bool rendered = field.image_reference && (!source_image || !pre_fx) && add_rendered(*field.image_reference);
  if (source_image && !rendered && eval.images) {
    const auto* image = source_image;
    const auto world = document.world_matrix(*field.image_reference);
    if (world) {
      input->image = eval.images(*image);
      input->image_bounds = {-image->width / 2, -image->height / 2, image->width, image->height};
      input->image_to_world = *world;
      include_rect(bounds, transformed_bounds(*world, input->image_bounds));
      hasher << field.image_reference->text() << world->a << world->b << world->c << world->d << world->tx << world->ty;
    }
  }
  if (!bounds) return {};

  for (const auto& bridge : curvature_roots(document, field.growth_bridges, field.id)) {
    const auto path = bridge_path(eval, document, bridge);
    if (!path) continue;
    input->bridges.push_back(path);
    auto reach = path->bounds;
    reach.x -= settings.bridge_thickness;
    reach.y -= settings.bridge_thickness;
    reach.width += settings.bridge_thickness * 2;
    reach.height += settings.bridge_thickness * 2;
    include_rect(bounds, reach);
    hasher << path_fingerprint(*path);
  }

  const auto add_seed = [&](const Uuid& id) {
    if (const auto world = document.world_matrix(id)) {
      const auto point = snapped_seed(outlines, transform_point(*world, {0, 0}));
      input->seeds.push_back(point);
      include_rect(bounds, {point.x, point.y, 0, 0});
      hasher << point.x << point.y;
    }
  };
  for (const auto& seed : field.growth_seeds) add_seed(seed);
  if (input->seeds.empty()) add_seed(field.id);

  input->world_bounds = *bounds;
#define VECTO_GROWTH_HASH_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (growth_solve_property("field.growth." S)) hasher << settings.M;
#define VECTO_GROWTH_HASH_CHOICE(S, M, LABEL, TYPE) \
  if (growth_solve_property("field.growth." S)) hasher << growth_name(settings.M);
#define VECTO_GROWTH_HASH_BOOL(S, M, LABEL) \
  if (growth_solve_property("field.growth." S)) hasher << (settings.M ? 1.0 : 0.0);
  VECTO_GROWTH_FIELD_PROPERTIES(VECTO_GROWTH_HASH_NUMBER, VECTO_GROWTH_HASH_CHOICE, VECTO_GROWTH_HASH_BOOL)
#undef VECTO_GROWTH_HASH_NUMBER
#undef VECTO_GROWTH_HASH_CHOICE
#undef VECTO_GROWTH_HASH_BOOL
  input->key = hasher.finish();
  return input;
}

struct CapturedInput final {
  std::shared_ptr<const GrowthSolveInput> input;
  std::optional<AffineTransform> primary;
};

// Revisions can repeat across Undo branches. Recapture the Solve Frame so source
// geometry participates in the existing downstream content-keyed map cache.
CapturedInput solve_input(const EvalContext& eval, const Document& document, const FieldIntent& field,
    const GrowthFieldSettings& settings, double current_frame) {
  const bool live = settings.resolve_every_frame || !eval.authored;
  const double frame = live ? current_frame : settings.solve_frame;
  if (live) return {capture_input(eval, document, field, settings), primary_world(document, field)};
  const auto revision = eval.authored->mutation_revision();
  const auto snapshot = sampled_document_at_frame(*eval.authored, frame, revision, {});
  const Document& at_frame = snapshot;
  auto context = eval;
  context.sampled = &at_frame;
  context.frame = frame;
  context.curves = {};
  context.regions = {};
  context.curve_document = nullptr;
  const auto* authored_field = at_frame.find_field(field.id);
  return {capture_input(context, at_frame, authored_field ? *authored_field : field, settings),
      primary_world(at_frame, authored_field ? *authored_field : field)};
}

// Distance travelled by the front: the integral of Speed since Delay. A keyed Speed
// integrates exactly, so changing it never moves the front backward or makes it jump.
double growth_clock(const EvalContext& eval, const Document& document, const FieldIntent& field, double frame) {
  const auto* authored = eval.authored ? eval.authored : &document;
  const auto* board = document.owning_artboard(field.id);
  const double fps = board ? authored->timeline(board->id).fps : authored->timeline().fps;
  if (!(fps > 0)) return 0;
  const double start = field.growth.delay * fps;
  if (frame <= start) return 0;
  const auto* base_field = authored->find_field(field.id);
  const double base = base_field ? base_field->growth.speed : field.growth.speed;
  const auto* track = authored->find_raw_only_animation_track(field.id, "field.growth.speed");
  if (!track || !track->enabled || track->keys.empty()) return field.growth.speed * (frame - start) / fps;
  const double integral = speed_track_integral(*track, start, frame, base, -100000.0, 100000.0);
  return std::isfinite(integral) ? integral / fps : field.growth.speed * (frame - start) / fps;
}

}  // namespace

std::shared_ptr<const PreparedGrowthField> PreparedGrowthField::prepare(const EvalContext& eval,
    const Document& document, const FieldIntent& field, AffineTransform owner_to_world) {
  if (field.growth_sources.empty() && !field.image_reference) {
    eval.warn("Growth Field: add Sources for the front to travel through");
    return {};
  }
  const double frame = eval.frame_of(document);
  const auto settings = solve_settings(eval, field);
  const auto cached = solve_input(eval, document, field, settings, frame);
  if (!cached.input) {
    eval.warn("Growth Field: Sources contain no artwork at the Solve Frame");
    return {};
  }
  if (!settings.resolve_every_frame && eval.authored)
    for (const auto& track : eval.authored->raw_only_animation_tracks())
      if (track.owner == field.id && growth_solve_property(track.property) && !track.keys.empty()) {
        eval.warn("Growth Field: turn on Re-solve Every Frame to animate its Rings and Solve settings");
        break;
      }
  auto result = std::make_shared<PreparedGrowthField>();
  result->input = cached.input;
  result->settings = field.growth;
  result->clock = growth_clock(eval, document, field, frame);
  // A moved source carries its map with it: read back through its Solve Frame placement.
  result->owner_to_solve = owner_to_world;
  const auto now = primary_world(document, field);
  if (now && cached.primary)
    if (const auto to_local = inverse(*now))
      result->owner_to_solve = compose(*cached.primary, compose(*to_local, owner_to_world));
  return result;
}

}  // namespace vecto::core
