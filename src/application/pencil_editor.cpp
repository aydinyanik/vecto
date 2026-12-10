#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "drawing_brush_attachment.hpp"
#include "path_cleanup_fit.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <numbers>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

bool finite_affine(const AffineTransform& value) noexcept {
  return is_finite(value.a) && is_finite(value.b) &&
      is_finite(value.c) && is_finite(value.d) &&
      is_finite(value.tx) && is_finite(value.ty);
}

Point add(Point left, Point right) noexcept {
  return {left.x + right.x, left.y + right.y};
}
Point subtract(Point left, Point right) noexcept {
  return {left.x - right.x, left.y - right.y};
}
Point scale(Point value, double amount) noexcept {
  return {value.x * amount, value.y * amount};
}
Point cubic_point(Point p0, Point p1, Point p2, Point p3, double t) noexcept {
  const double u = 1.0 - t;
  return add(add(scale(p0, u * u * u), scale(p1, 3.0 * u * u * t)),
             add(scale(p2, 3.0 * u * t * t), scale(p3, t * t * t)));
}

struct CubicHalves final {
  std::array<Point, 4> left;
  std::array<Point, 4> right;
};
CubicHalves split_cubic(std::array<Point, 4> value, double t) noexcept {
  const auto mix = [t](Point a, Point b) {
    return Point{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
  };
  const Point p01 = mix(value[0], value[1]);
  const Point p12 = mix(value[1], value[2]);
  const Point p23 = mix(value[2], value[3]);
  const Point p012 = mix(p01, p12);
  const Point p123 = mix(p12, p23);
  const Point point = mix(p012, p123);
  return {{{value[0], p01, p012, point}},
          {{point, p123, p23, value[3]}}};
}

#include "pencil_projective_fit.inc"

// The selected anchors of `owner`; Clean Up refits only these when any are selected.
std::vector<Uuid> selected_path_anchors(const std::vector<PathComponentRef>& components, const Uuid& owner) {
  std::vector<Uuid> anchors;
  for (const auto& component : components)
    if (component.owner == owner && component.component == PathComponent::anchor) anchors.push_back(component.anchor);
  return anchors;
}
}  // namespace

const geometry::PencilFitResult& PencilCommands::pencil_source_fit(const PencilStrokeState& stroke) const {
  if (!stroke.fitted) {
    stroke.fitted = geometry::fit_pencil_stroke(stroke.samples, stroke.smoothing, stroke.close_path);
    if (*stroke.fitted && stroke.projective_screen_to_local)
      project_pencil_fit(*stroke.fitted, *stroke.projective_screen_to_local);
  }
  return *stroke.fitted;
}

std::shared_ptr<const CanonicalPath> PencilCommands::pencil_projected_preview() const {
  if (!editor_.tools_.pencil_stroke || !editor_.tools_.pencil_stroke->projective_screen_to_local) return {};
  const auto& fit = pencil_source_fit(*editor_.tools_.pencil_stroke);
  if (!fit) return {};
  return project_perspective_path(pencil_source_preview(), editor_.tools_.pencil_stroke->local_to_world);
}

std::shared_ptr<const CanonicalPath> PencilCommands::pencil_source_preview() const {
  if (!editor_.tools_.pencil_stroke) return {};
  const auto& fit = pencil_source_fit(*editor_.tools_.pencil_stroke);
  return fit ? pencil_fit_path(fit, editor_.tools_.pencil_stroke->close_path) : nullptr;
}

bool PencilCommands::pencil_active() const noexcept { return editor_.tools_.pencil_active; }

std::optional<PencilStrokeStatus> PencilCommands::pencil_stroke_status() const noexcept {
  if (!editor_.tools_.pencil_stroke) return std::nullopt;
  return PencilStrokeStatus{editor_.tools_.pencil_stroke->samples.size(),
                            editor_.tools_.pencil_stroke->smoothing,
                            editor_.tools_.pencil_stroke->close_path,
                            editor_.tools_.pencil_stroke->pressure_available};
}

ActionResult PencilCommands::activate_pencil() {
  if (!editor_.session_.document_open) return failure("cannot activate Pencil in a closed document");
  if (editor_.session_.transaction) return failure("finish the active edit before activating Pencil");
  editor_.tools_.pen_session.reset();
  editor_.tools_.pen_active = false;
  editor_.tools_.pencil_stroke.reset();
  editor_.tools_.pencil_active = true;
  editor_.tools_.move_select_active = false;
  return success();
}

ActionResult PencilCommands::deactivate_pencil() {
  editor_.tools_.pencil_stroke.reset();
  editor_.tools_.pencil_active = false;
  editor_.tools_.move_select_active = true;
  return success();
}

ActionResult PencilCommands::begin_pencil_stroke(
    geometry::PencilSample first_sample, AffineTransform screen_to_world,
    double smoothing, bool close_path,
    std::optional<PencilSculptTarget> sculpt_target, std::optional<double> knife_width,
    std::optional<BlobBrushSettings> blob) {
  if (!editor_.tools_.pencil_active) return failure("activate Pencil before drawing");
  if (!editor_.session_.document_open) return failure("cannot draw in a closed document");
  if (editor_.session_.transaction) return failure("finish the active edit before drawing");
  if (editor_.tools_.pencil_stroke) return failure("a Pencil stroke is already active");
  const auto* board = editor_.session_.document.find_artboard(editor_.session_.active_artboard_id);
  const auto board_inverse = board ? inverse(affine_from(board->transform))
                                   : std::nullopt;
  if (!board || !board_inverse || !finite_affine(screen_to_world) ||
      !inverse(screen_to_world) || !is_finite(first_sample.position.x) ||
      !is_finite(first_sample.position.y) ||
      !is_finite(first_sample.pressure) || !is_finite(smoothing))
    return failure("Pencil sample cannot be transformed into the active artboard");
  first_sample.pressure = first_sample.pressure_available
      ? std::clamp(first_sample.pressure, 0.0, 1.0) : 1.0;
  PencilStrokeState state;
  if (knife_width) {
    if (!is_finite(*knife_width) || *knife_width < 0 || *knife_width > 1e6 || sculpt_target)
      return failure("Knife width must be between 0 and 1000000 document units");
    state.knife_targets = editor_.session_.document.hierarchy_roots(editor_.session_.selection.ordered);
    if (state.knife_targets.empty()) return failure("Select artwork or a Knife before drawing a cut");
    state.knife_width = knife_width;
  }
  if (blob) {
    if (knife_width || sculpt_target || !is_finite(blob->size) || blob->size <= 0 || blob->size > 1e6)
      return failure("Blob Brush size must be greater than 0 and at most 1000000 document units");
    if (editor_.perspective.drawing_plane())
      return failure("Blob Brush draws on the artboard; turn off the perspective drawing plane first");
    state.blob = blob;
  }
  state.samples.push_back(first_sample);
  state.screen_to_local = compose(*board_inverse, screen_to_world);
  const auto target = editor_.perspective.drawing_target();
  if (!target) return failure("The drawing plane is unavailable");
  state.target = *target;
  state.local_to_world = projective(affine_from(board->transform));
  if (const auto plane = editor_.perspective.drawing_plane()) {
    if (knife_width && !std::ranges::all_of(state.knife_targets, [&](const Uuid& id) {
          return perspective_ancestor(editor_.session.evaluated_document(), id, PerspectiveRole::plane) == plane;
        })) return failure("Draw a cut on one perspective plane at a time");
    const auto mapping = perspective_plane_mapping(editor_.session.evaluated_document(), *plane);
    if (!mapping) return failure("The drawing plane cannot be inverted");
    state.projective_screen_to_local = compose(mapping->world_to_plane, projective(screen_to_world));
    state.local_to_world = mapping->plane_to_world;
  }
  if (sculpt_target) {
    const auto* path = editor_.session_.document.find_path(sculpt_target->path);
    const auto world = path ? editor_.session_.document.world_matrix(path->id) : std::nullopt;
    const auto local = world ? inverse(*world) : std::nullopt;
    const auto contour = path ? std::ranges::find(
        path->contours, sculpt_target->contour, &PathContourIntent::id)
                              : std::vector<PathContourIntent>::const_iterator{};
    if (!path || !local || contour == path->contours.end() ||
        std::ranges::find(contour->segments, sculpt_target->segment) ==
            contour->segments.end() ||
        editor_.session_.document.effective_lock(path->id, LockScope::transform))
      return failure("Sculpt target is unavailable or locked");
    state.screen_to_local = compose(*local, screen_to_world);
    if (perspective_ancestor(editor_.session.evaluated_document(), path->id, PerspectiveRole::plane)) {
      const auto mapping = perspective_object_mapping(editor_.session.evaluated_document(), path->id);
      const auto backward = mapping ? mapping->inverted() : std::nullopt;
      if (!backward) return failure("The Sculpt plane cannot be inverted");
      state.local_to_world = *mapping;
      state.projective_screen_to_local = compose(*backward, projective(screen_to_world));
    }
    sculpt_target->parameter = std::clamp(sculpt_target->parameter, 0.001, 0.999);
    state.sculpt_target = std::move(sculpt_target);
  }
  state.smoothing = std::clamp(smoothing, 0.0, 100.0);
  state.close_path = close_path && !state.sculpt_target;
  state.pressure_available = first_sample.pressure_available;
  editor_.tools_.pencil_stroke = std::move(state);
  add_blob_sample(*editor_.tools_.pencil_stroke, first_sample);
  if (editor_.tools_.drawing_brush && editor_.tools_.drawing_brush->brush_randomize_per_stroke && !editor_.tools_.drawing_brush->brush_lock_seed)
    editor_.tools_.drawing_brush->brush_seed = std::fmod(editor_.tools_.drawing_brush->brush_seed * 1664525. + 1013904223., 2147483648.);
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  return success();
}

ActionResult PencilCommands::append_pencil_samples(
    const std::vector<geometry::PencilSample>& samples) {
  if (!editor_.tools_.pencil_stroke) return failure("there is no active Pencil stroke");
  for (auto sample : samples) {
    if (editor_.tools_.pencil_stroke->projective_screen_to_local) {
      const auto local = editor_.tools_.pencil_stroke->projective_screen_to_local->map(sample.position);
      if (!local || !editor_.tools_.pencil_stroke->local_to_world.in_front(*local)) {
        editor_.tools_.pencil_stroke.reset();
        editor_.evaluation_.set_quality(EvaluationQuality::preview);
        return failure("Pencil stroke cancelled at the perspective horizon");
      }
    }
    if (!is_finite(sample.position.x) || !is_finite(sample.position.y) ||
        !is_finite(sample.pressure)) {
      editor_.tools_.pencil_stroke.reset();
      editor_.evaluation_.set_quality(EvaluationQuality::preview);
      return failure("Pencil input contains a non-finite sample");
    }
    sample.pressure = sample.pressure_available
        ? std::clamp(sample.pressure, 0.0, 1.0) : 1.0;
    editor_.tools_.pencil_stroke->pressure_available =
        editor_.tools_.pencil_stroke->pressure_available && sample.pressure_available;
    editor_.tools_.pencil_stroke->samples.push_back(sample);
    add_blob_sample(*editor_.tools_.pencil_stroke, sample);
    editor_.tools_.pencil_stroke->brush_preview.reset();
    editor_.tools_.pencil_stroke->fitted.reset();
  }
  return success();
}

ActionResult PencilCommands::commit_pencil_stroke() {
  if (!editor_.tools_.pencil_stroke) return failure("there is no active Pencil stroke");
  PencilStrokeState stroke = std::move(*editor_.tools_.pencil_stroke);
  editor_.tools_.pencil_stroke.reset();
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  try {
    // Blob Brush commits its live area as drawn; it never fits a centerline.
    if (stroke.blob) return commit_blob_area(stroke);
    auto fitted = pencil_source_fit(stroke);
    if (!fitted) return failure(std::move(fitted.error));

    PathContourIntent contour;
    contour.id = make_uuid_v7();
    contour.closed = stroke.close_path;
    contour.anchors.reserve(fitted.cubics.size() + (stroke.close_path ? 0U : 1U));
    contour.segments.reserve(fitted.cubics.size());

    const auto local = [&](Point screen) {
      return stroke.projective_screen_to_local ? screen : transform_point(stroke.screen_to_local, screen);
    };
    contour.anchors.push_back(fitted_anchor(local(fitted.cubics.front().start)));
    for (const auto& cubic : fitted.cubics) {
      const Point start = local(cubic.start);
      const Point control1 = local(cubic.control1);
      const Point control2 = local(cubic.control2);
      const Point end = local(cubic.end);
      contour.anchors.back().outgoing = subtract(control1, start);
      auto anchor = fitted_anchor(end);
      anchor.incoming = subtract(control2, end);
      contour.anchors.push_back(std::move(anchor));
      contour.segments.push_back(make_uuid_v7());
    }
    if (stroke.close_path) {
      if (contour.anchors.size() < 2)
        return failure("closed Pencil fit produced invalid topology");
      contour.anchors.front().incoming = contour.anchors.back().incoming;
      contour.anchors.pop_back();
      if (!stroke.knife_width) smooth_fitted_closure(contour);
    }

    if (stroke.knife_width) return commit_knife_contour(std::move(contour), std::move(fitted.pressure), stroke);
    if (stroke.sculpt_target) {
      const auto target = *stroke.sculpt_target;
      const auto* source = editor_.session_.document.find_path(target.path);
      if (!source) return failure("Sculpt target disappeared");
      PathIntent replacement = *source;
      auto target_contour = std::ranges::find(
          replacement.contours, target.contour, &PathContourIntent::id);
      if (target_contour == replacement.contours.end())
        return failure("Sculpt contour disappeared");
      const auto target_segment = std::ranges::find(
          target_contour->segments, target.segment);
      if (target_segment == target_contour->segments.end())
        return failure("Sculpt segment disappeared");
      const std::size_t index = static_cast<std::size_t>(
          std::distance(target_contour->segments.begin(), target_segment));
      const auto& source_start = target_contour->anchors[index];
      const auto& source_end = target_contour->anchors[
          (index + 1) % target_contour->anchors.size()];
      const Point p0 = source_start.position;
      const Point p1 = source_start.outgoing
          ? add(p0, *source_start.outgoing) : p0;
      const Point p3 = source_end.position;
      const Point p2 = source_end.incoming
          ? add(p3, *source_end.incoming) : p3;
      const auto split = split_cubic({p0, p1, p2, p3}, target.parameter);

      PathContourIntent sculpted;
      sculpted.id = target_contour->id;
      sculpted.closed = false;
      sculpted.anchors.assign(target_contour->anchors.begin(),
                              target_contour->anchors.begin() +
                                  static_cast<std::ptrdiff_t>(index + 1));
      sculpted.segments.assign(target_contour->segments.begin(),
                               target_contour->segments.begin() +
                                   static_cast<std::ptrdiff_t>(index));
      sculpted.anchors.back().outgoing = subtract(split.left[1], split.left[0]);
      auto junction = fitted_anchor(split.left[3]);
      junction.incoming = subtract(split.left[2], split.left[3]);
      junction.outgoing = contour.anchors.front().outgoing;
      sculpted.anchors.push_back(std::move(junction));
      sculpted.segments.push_back(target.segment);
      for (std::size_t anchor = 1; anchor < contour.anchors.size(); ++anchor) {
        sculpted.anchors.push_back(contour.anchors[anchor]);
        sculpted.segments.push_back(contour.segments[anchor - 1]);
      }
      *target_contour = std::move(sculpted);

      const auto before = editor_.snapshot();
      Document candidate = editor_.session_.document;
      if (!candidate.replace_path(target.path, std::move(replacement)))
        return failure("Sculpt edit failed atomically");
      editor_.session_.document = std::move(candidate);
      editor_.session_.selection.ordered = {target.path};
      editor_.session_.selection.primary = target.path;
      editor_.session_.selection.range_anchor = target.path;
      editor_.session_.path_components.clear();
      editor_.session_.primary_path_component.reset();
      editor_.evaluate();
      editor_.push_history("Sculpt Pencil Path", before);
      return success();
    }

    double minimum_x = std::numeric_limits<double>::infinity();
    double minimum_y = std::numeric_limits<double>::infinity();
    double maximum_x = -std::numeric_limits<double>::infinity();
    double maximum_y = -std::numeric_limits<double>::infinity();
    for (const auto& anchor : contour.anchors) {
      minimum_x = std::min(minimum_x, anchor.position.x);
      minimum_y = std::min(minimum_y, anchor.position.y);
      maximum_x = std::max(maximum_x, anchor.position.x);
      maximum_y = std::max(maximum_y, anchor.position.y);
    }
    const Point center{(minimum_x + maximum_x) * 0.5,
                       (minimum_y + maximum_y) * 0.5};
    TransformIntent transform;
    // Equal position and origin preserve the fitted artboard coordinates while
    // establishing the persistent transform pivot at the fitted path center.
    transform.position = center;
    transform.origin = center;

    const auto before = editor_.snapshot();
    Document candidate = editor_.session_.document;
    const auto* board = candidate.find_artboard(editor_.session_.active_artboard_id);
    if (!board) return failure("Pencil target artboard is unavailable");
    auto target = stroke.target;
    DrawingLayerCommands::VectorCelSlot slot;
    if (target.parent && !editor_.perspective.drawing_plane()) {
      // A Drawing Layer's shown cel (created or made mixed when needed): the contour was
      // fitted in artboard space, so map it into the cel's space.
      if (const auto prepared = editor_.drawing_layers.prepare_vector_target(candidate, target, slot); !prepared.ok) return prepared;
      const auto parent = candidate.world_matrix(*target.parent);
      const auto to_local = parent ? inverse(*parent) : std::nullopt;
      if (!to_local) return failure("The cel transform cannot be inverted");
      const auto map = compose(*to_local, affine_from(candidate.find_artboard(editor_.session_.active_artboard_id)->transform));
      const auto vector = [&](Point v) { return Point{map.a * v.x + map.c * v.y, map.b * v.x + map.d * v.y}; };
      for (auto& anchor : contour.anchors) {
        anchor.position = transform_point(map, anchor.position);
        if (anchor.incoming) anchor.incoming = vector(*anchor.incoming);
        if (anchor.outgoing) anchor.outgoing = vector(*anchor.outgoing);
      }
      transform.position = transform.origin = transform_point(map, center);
    }
    const Uuid owner = candidate.create_path(
        target, transform,
        {std::move(contour)}, std::move(fitted.pressure));
    if (owner.text().empty()) return failure("Pencil path creation failed atomically");
    if (const auto placed = editor_.drawing_layers.place_vector_drawing(candidate, owner, slot); !placed.ok) return placed;
    if (editor_.tools_.drawing_brush && !attach_drawing_brush(candidate, owner, *editor_.tools_.drawing_brush))
      return failure("Brush stroke creation failed atomically");
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = {owner};
    editor_.session_.selection.primary = owner;
    editor_.session_.selection.range_anchor = owner;
    editor_.session_.selected_effect.reset();
    editor_.session_.path_components.clear();
    editor_.session_.primary_path_component.reset();
    editor_.evaluate();
    editor_.push_history(editor_.tools_.drawing_brush ? "Draw Brush Stroke" : "Draw Pencil Stroke", before);
    return success();
  } catch (const std::exception&) {
    return failure("Pencil curve fitting failed");
  } catch (...) {
    return failure("Pencil curve fitting failed");
  }
}

ActionResult PencilCommands::cancel_pencil_stroke() {
  if (!editor_.tools_.pencil_stroke) return failure("there is no active Pencil stroke");
  editor_.tools_.pencil_stroke.reset();
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  return success();
}

std::optional<PathIntent> PencilCommands::preview_pencil_cleanup(
    const Uuid& owner, double cleanup, AffineTransform local_to_screen, std::optional<double> corner_angle) const {
  const auto* source = editor_.session_.document.find_path(owner);
  if (!source || editor_.session_.document.effective_lock(owner, LockScope::transform))
    return std::nullopt;
  try {
    return make_cleanup_candidate(*source, cleanup, local_to_screen, corner_angle,
                                  selected_path_anchors(editor_.session_.path_components, owner)).path;
  } catch (...) {
    return std::nullopt;
  }
}

ActionResult PencilCommands::cleanup_pencil_path(
    const Uuid& owner, double cleanup, AffineTransform local_to_screen, std::optional<double> corner_angle) {
  if (editor_.session_.transaction) return failure("finish the active edit before cleaning a path");
  const auto* source = editor_.session_.document.find_path(owner);
  if (!source || editor_.session_.document.effective_lock(owner, LockScope::transform))
    return failure("editable path is unavailable or locked");
  try {
    const auto selected = selected_path_anchors(editor_.session_.path_components, owner);
    auto candidate = make_cleanup_candidate(*source, cleanup, local_to_screen, corner_angle, selected);
    if (!candidate.path) return failure(std::move(candidate.error));
    // A point cleanup keeps its refit run selected so Apply can repeat on it.
    std::vector<PathComponentRef> reselected;
    for (const auto& contour : candidate.path->contours)
      for (const auto& anchor : contour.anchors)
        if (std::ranges::find(selected, anchor.id) != selected.end() ||
            std::ranges::find(candidate.refit_anchors, anchor.id) != candidate.refit_anchors.end())
          reselected.push_back({owner, contour.id, anchor.id, PathComponent::anchor});
    const auto before = editor_.snapshot();
    if (!editor_.session_.document.replace_path(owner, std::move(*candidate.path)))
      return failure("Cleanup failed atomically");
    editor_.session_.path_components = std::move(reselected);
    editor_.session_.primary_path_component.reset();
    if (!editor_.session_.path_components.empty())
      editor_.session_.primary_path_component = editor_.session_.path_components.front();
    editor_.evaluate();
    editor_.push_history("Clean Up Path", before);
    return success();
  } catch (...) {
    return failure("Path cleanup failed");
  }
}

ActionResult PencilCommands::set_path_pressure_profile(
    const Uuid& path, std::vector<PathPressureKnot> pressure_profile) {
  if (editor_.session_.transaction) return failure("finish the active edit before changing pressure");
  if (!editor_.session_.document.find_path(path)) return failure("editable path is unavailable");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_path_pressure(path, std::move(pressure_profile)))
    return failure("pressure profile is invalid");
  editor_.evaluate();
  editor_.push_history("Set Path Pressure", before);
  return success();
}


const std::optional<AppearanceEntry>& PencilCommands::drawing_brush() const noexcept { return editor_.tools_.drawing_brush; }

}  // namespace vecto::core
