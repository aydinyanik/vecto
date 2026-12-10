#include "vecto/core/editor_core.hpp"
#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/material.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/primitive_frame.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/contour_fit.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace vecto::core {
namespace {
using SharedPath = std::shared_ptr<const CanonicalPath>;

ActionResult fail(std::string message) { return {false, std::move(message)}; }

bool overlaps(const Rect& a, const Rect& b) {
  return a.x <= b.x + b.width && b.x <= a.x + a.width && a.y <= b.y + b.height && b.y <= a.y + a.height;
}

bool selection_reaches(const Document& document, const std::vector<Uuid>& selection, const Uuid& path) {
  for (auto id = std::optional{path}; id; id = document.parent_of(*id))
    if (std::ranges::find(selection, *id) != selection.end()) return true;
  return false;
}

// Blob Brush output: one enabled solid Fill, no enabled Stroke and no style.
std::optional<Color> blob_color(const Document& document, const Uuid& path) {
  const auto* appearance = document.appearance.appearance_of(path);
  if (!appearance || !appearance->style_tags.empty()) return std::nullopt;
  std::optional<Color> color;
  for (const auto& entry : appearance->base_entries) {
    if (!entry.enabled) continue;
    if (entry.kind != AppearanceEntryKind::fill || color || entry.material.type != FillMaterialType::solid)
      return std::nullopt;
    color = entry.color;
  }
  return color;
}

bool filled(const Document& document, const Uuid& path) {
  const auto* entries = document.appearance.appearance_entries({AppearanceOwnerKind::base, path});
  return entries && std::ranges::any_of(*entries, [](const AppearanceEntry& entry) {
    return entry.enabled && entry.kind == AppearanceEntryKind::fill;
  });
}

bool animated(const Document& document, const Uuid& owner, std::string_view prefix) {
  return std::ranges::any_of(document.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
    return track.owner == owner && track.property.starts_with(prefix);
  });
}

bool point_animated(const Document& document, const Uuid& path) {
  return animated(document, path, kPathPointAnimationPrefix);
}

// Closed primitives the brush can turn into editable paths; animated parameters
// and artboard-following Backgrounds would lose their meaning as curves.
bool editable_primitive(const Document& document, const PrimitiveIntent& primitive) {
  return primitive.children.empty() && !open_primitive(primitive.kind) && !artboard_frame_primitive(primitive.kind) &&
      !animated(document, primitive.id, "primitive.");
}

// A path's or editable primitive's outline in its own space, as Convert to Curves builds it.
CanonicalPath local_outline(const Document& document, const Document& sampled, const Uuid& id) {
  if (const auto* path = document.find_path(id)) return make_editable_path(*path);
  auto primitive = artboard_sized_primitive(document, *document.find_primitive(id));
  if (const auto assigned = layout_assigned_frame(sampled, id)) {
    primitive.width = assigned->width;
    primitive.height = assigned->height;
  }
  return make_primitive_path(primitive);
}

SharedPath boolean(std::vector<SharedPath> operands, BooleanMode mode) {
  const auto result = evaluate_boolean_paths(operands, mode, {EvaluationQuality::final, 0.25});
  return result.warning ? nullptr : result.path ? result.path : std::make_shared<const CanonicalPath>();
}

double sweep_tolerance(double size) { return std::clamp(size * 0.002, 0.005, 0.1); }
}  // namespace

// The Blob Brush area, built live: every sample adds a disc whose diameter follows
// pen pressure, and the area is the union of the hulls of consecutive discs. Discs
// that one hull already covers share it, so finished hulls never change and each
// sample costs the same however long the stroke is.
struct BlobSweepState final {
  struct Disc final { Point center; double radius; };
  double size{};
  std::vector<Disc> discs;  // artboard space
  std::size_t run{};        // first disc of the open hull
  CanonicalPath finished;   // hulls that later samples no longer change
  double pressure{-1.0};    // pen pressure, averaged along the stroke
};

namespace {
using Disc = BlobSweepState::Disc;

// Appends an arc as line segments within `tolerance` of the circle, and never
// coarser than a 2% radius chord error, so small and zoomed brushes stay round.
void append_arc(CanonicalPath& path, const Disc& disc, double from, double to, double tolerance) {
  const double error = std::min(tolerance, disc.radius * 0.003);
  const double step = 2.0 * std::acos(std::max(0.0, 1.0 - error / disc.radius));
  const auto count = static_cast<int>(std::clamp(std::ceil((to - from) / std::max(step, 0.02)), 2.0, 512.0));
  for (int index = 0; index <= count; ++index) {
    const double angle = from + (to - from) * index / count;
    const Point point{disc.center.x + std::cos(angle) * disc.radius, disc.center.y + std::sin(angle) * disc.radius};
    path.elements.push_back({path.elements.empty() || path.elements.back().verb == PathVerb::close
        ? PathVerb::move : PathVerb::line, {point}});
  }
}

// The hull of two discs; hulls share one orientation, so nonzero fill is their union.
void append_hull(CanonicalPath& path, const Disc& a, const Disc& b, double tolerance) {
  const double dx = b.center.x - a.center.x, dy = b.center.y - a.center.y;
  const double distance = std::hypot(dx, dy);
  if (distance + std::min(a.radius, b.radius) <= std::max(a.radius, b.radius)) {
    append_arc(path, a.radius >= b.radius ? a : b, 0.0, 2.0 * std::numbers::pi, tolerance);
  } else {
    // External tangents touch both discs at direction ± spread.
    const double direction = std::atan2(dy, dx);
    const double spread = std::acos(std::clamp((a.radius - b.radius) / distance, -1.0, 1.0));
    append_arc(path, b, direction - spread, direction + spread, tolerance);
    append_arc(path, a, direction + spread, direction - spread + 2.0 * std::numbers::pi, tolerance);
  }
  path.elements.push_back({PathVerb::close, {}});
}

void include_bounds(CanonicalPath& path) {
  if (path.elements.empty()) return;
  double left = path.elements.front().points[0].x, right = left;
  double top = path.elements.front().points[0].y, bottom = top;
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::close) continue;
    left = std::min(left, element.points[0].x); right = std::max(right, element.points[0].x);
    top = std::min(top, element.points[0].y); bottom = std::max(bottom, element.points[0].y);
  }
  path.bounds = {left, top, right - left, bottom - top};
}

// True when the hull of discs[from] and discs[to] covers every disc between them within tolerance.
bool covered(const std::vector<Disc>& discs, std::size_t from, std::size_t to, double tolerance) {
  const auto& a = discs[from];
  const auto& b = discs[to];
  const double dx = b.center.x - a.center.x, dy = b.center.y - a.center.y;
  const double span = dx * dx + dy * dy;
  for (std::size_t index = from + 1; index < to; ++index) {
    const auto& disc = discs[index];
    const double u = span > 0 ? std::clamp(((disc.center.x - a.center.x) * dx + (disc.center.y - a.center.y) * dy) / span, 0.0, 1.0) : 0.0;
    const double offset = std::hypot(a.center.x + dx * u - disc.center.x, a.center.y + dy * u - disc.center.y);
    if (offset + std::abs(a.radius + (b.radius - a.radius) * u - disc.radius) > tolerance) return false;
  }
  return true;
}

// The finished hulls plus the open one: the live preview and the committed area.
CanonicalPath sweep_area(const BlobSweepState& sweep) {
  CanonicalPath area = sweep.finished;
  const double tolerance = sweep_tolerance(sweep.size);
  if (sweep.discs.size() == 1) {
    append_arc(area, sweep.discs.front(), 0.0, 2.0 * std::numbers::pi, tolerance);
    area.elements.push_back({PathVerb::close, {}});
  } else if (!sweep.discs.empty()) {
    append_hull(area, sweep.discs[sweep.run], sweep.discs.back(), tolerance);
  }
  include_bounds(area);
  return area;
}

// The stroke's filled area in drawing-board space, refit as curves.
SharedPath stroke_area(const BlobSweepState& sweep) {
  const auto merged = normalize_canonical_fill(sweep_area(sweep));
  if (merged.warning || !merged.path) return std::make_shared<const CanonicalPath>();
  return std::make_shared<const CanonicalPath>(geometry::fit_closed_contours(*merged.path, std::clamp(sweep.size * 0.01, 0.02, 0.25)));
}
}  // namespace

void PencilCommands::add_blob_sample(PencilStrokeState& stroke, const geometry::PencilSample& sample) {
  if (!stroke.blob) return;
  if (!stroke.blob_sweep) stroke.blob_sweep = std::make_shared<BlobSweepState>(BlobSweepState{stroke.blob->size, {}, 0, {}, -1.0});
  auto& sweep = *stroke.blob_sweep;
  const double size = sweep.size;
  const double tolerance = sweep_tolerance(size);
  const Point center = transform_point(stroke.screen_to_local, sample.position);
  double pressure = 1.0;
  if (stroke.blob->pressure && sample.pressure_available) {
    // Averaged over about a quarter of the brush, so pen jitter does not bulge the edge.
    const double raw = std::clamp(sample.pressure, 0.0, 1.0);
    const double distance = sweep.discs.empty() ? 0.0
        : std::hypot(center.x - sweep.discs.back().center.x, center.y - sweep.discs.back().center.y);
    sweep.pressure = sweep.pressure < 0 ? raw : sweep.pressure + (raw - sweep.pressure) * (1.0 - std::exp(-distance / (size * 0.25)));
    pressure = sweep.pressure;
  }
  const Disc disc{center, std::max(size * 0.5 * pressure, std::max(size * 0.02, 0.05))};
  if (!sweep.discs.empty()) {
    const auto& last = sweep.discs.back();
    if (std::hypot(center.x - last.center.x, center.y - last.center.y) < tolerance &&
        std::abs(disc.radius - last.radius) < tolerance) return;
  }
  sweep.discs.push_back(disc);
  const auto last = sweep.discs.size() - 1;
  if (last - sweep.run >= 2 && (last - sweep.run > 64 || !covered(sweep.discs, sweep.run, last, tolerance))) {
    append_hull(sweep.finished, sweep.discs[sweep.run], sweep.discs[last - 1], tolerance);
    sweep.run = last - 1;
  }
}

// The live preview is the area the stroke will commit, before its curve refit.
std::shared_ptr<const DrawItem> PencilCommands::blob_brush_preview() const {
  const auto& stroke = editor_.tools_.pencil_stroke;
  if (!stroke || !stroke->blob || !stroke->blob_sweep) return {};
  if (stroke->brush_preview) return stroke->brush_preview;
  const auto* board = editor_.session_.document.find_artboard(stroke->target.artboard);
  if (!board) return {};
  auto settings = *stroke->blob;
  if (settings.erase) settings.color = {232, 104, 116, 150};
  auto area = sweep_area(*stroke->blob_sweep);
  AppearanceEntry fill;
  fill.kind = AppearanceEntryKind::fill;
  fill.color = settings.color;
  auto entry = evaluate_appearance_entry(fill);
  const auto path = std::make_shared<const CanonicalPath>(std::move(area));
  auto item = std::make_shared<DrawItem>();
  item->world_matrix = affine_from(board->transform);
  item->path = path;
  item->local_bounds = path->bounds;
  item->appearance_program.push_back(std::move(entry));
  item->appearance_resolved = true;
  stroke->brush_preview = item;
  return item;
}

// Blob Brush: a painted stroke welds into every touching
// filled path of the same color (into the topmost one); an erase stroke cuts
// itself out of the touched filled paths. Results are ordinary editable paths.
ActionResult PencilCommands::commit_blob_area(const PencilStrokeState& stroke) {
  const auto& settings = *stroke.blob;
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const auto* board = candidate.find_artboard(stroke.target.artboard);
  if (!board) return fail("Blob Brush artboard is unavailable");
  const auto board_id = board->id;
  const auto board_world = affine_from(board->transform);

  if (!stroke.blob_sweep) return fail("Blob Brush stroke has no samples");
  const auto stroke_local = stroke_area(*stroke.blob_sweep);
  const auto stroke_world = transform_canonical_path(stroke_local, board_world);
  if (!stroke_world || stroke_world->elements.empty()) return fail("Blob Brush stroke has no area");

  // On a Drawing Layer the brush works in the shown cel only (the scene holds no other cel).
  std::optional<Uuid> drawing_layer;
  if (stroke.target.parent && !editor_.perspective.drawing_plane())
    for (std::optional<Uuid> cursor = stroke.target.parent; cursor && !drawing_layer; cursor = candidate.parent_of(*cursor))
      if (const auto* group = candidate.find_group(*cursor); group && group->drawing_sheet) drawing_layer = cursor;
  const auto in_layer = [&](const Uuid& id) {
    for (auto cursor = candidate.parent_of(id); cursor; cursor = candidate.parent_of(*cursor))
      if (cursor == drawing_layer) return true;
    return false;
  };
  // Scene order is back to front; the last touched path is the topmost.
  std::unordered_map<std::string, std::size_t> depth;
  const auto& items = editor_.evaluation_.evaluator().scene().items;
  for (std::size_t index = 0; index < items.size(); ++index) depth[items[index].owner.text()] = index;
  const auto& sampled = editor_.session.evaluated_document();
  const auto& selection = editor_.session_.selection.ordered;
  // Filled paths and closed primitives the brush may edit, in scene order.
  struct Candidate { Uuid id; std::size_t depth; bool selected; };
  std::vector<Candidate> candidates;
  const auto consider = [&](const Uuid& id, bool editable) {
    const auto* owner_board = candidate.owning_artboard(id);
    const auto order = depth.find(id.text());
    if (!editable || !owner_board || owner_board->id != board_id || order == depth.end() || (drawing_layer && !in_layer(id)) ||
        !candidate.effective_visibility(id) || candidate.effective_lock(id, LockScope::hierarchy) ||
        candidate.effective_lock(id, LockScope::full_branch) || !filled(candidate, id))
      return;
    candidates.push_back({id, order->second, selection_reaches(candidate, selection, id)});
  };
  for (const auto& path : candidate.paths()) consider(path.id, path.children.empty() && !point_animated(candidate, path.id));
  for (const auto& primitive : candidate.primitives()) consider(primitive.id, editable_primitive(candidate, primitive));
  std::ranges::sort(candidates, {}, &Candidate::depth);
  // Lock to Selection: only selected shapes change, whatever their color, and a
  // painted stroke always goes into one of them.
  const bool locked = settings.lock_to_selection && std::ranges::any_of(candidates, &Candidate::selected);

  struct Touched { Uuid id; AffineTransform world; SharedPath shape; std::optional<Color> color; };
  const auto outline = [&](const Uuid& id) -> std::optional<Touched> {
    const auto world = sampled.world_matrix(id);
    if (!world || !inverse(*world)) return std::nullopt;
    auto shape = transform_canonical_path(std::make_shared<const CanonicalPath>(local_outline(candidate, sampled, id)), *world);
    if (!shape) return std::nullopt;
    return Touched{id, *world, std::move(shape), blob_color(candidate, id)};
  };
  std::vector<Touched> touched;  // back to front
  for (const auto& entry : candidates) {
    if (locked ? !entry.selected : !settings.erase && blob_color(candidate, entry.id) != settings.color) continue;
    auto target = outline(entry.id);
    if (!target || !overlaps(target->shape->bounds, stroke_world->bounds)) continue;
    const auto common = boolean({stroke_world, target->shape}, BooleanMode::intersection);
    if (common && !common->elements.empty()) touched.push_back(std::move(*target));
  }

  // Replaces a path's geometry with a world-space result in its own space. A
  // primitive becomes an editable path with the same identity, so it keeps its appearance.
  const auto replace = [&](const Touched& target, const CanonicalPath& world_shape) {
    const auto local = transform_canonical_path(std::make_shared<const CanonicalPath>(world_shape),
                                                *inverse(target.world));
    const auto rebuild = [&](const auto& source) {
      auto path = editable_path_from_canonical(*local, target.id, source.name, source.transform, source.parent, {});
      path.visibility = source.visibility;
      path.locks = source.locks;
      path.enabled = source.enabled;
      return path;
    };
    if (const auto* primitive = candidate.find_primitive(target.id))
      return candidate.replace_with_path(target.id, rebuild(*primitive));
    return candidate.replace_path(target.id, rebuild(*candidate.find_path(target.id)));
  };

  std::optional<Uuid> result;
  std::size_t merged_count{};
  if (settings.erase) {
    if (touched.empty()) return {true, {}};
    for (const auto& target : touched) {
      const auto remaining = boolean({target.shape, stroke_world}, BooleanMode::difference);
      if (!remaining) return fail("Blob Brush could not erase from a path");
      if (remaining->elements.empty() ? !candidate.erase_nodes({target.id}) : !replace(target, *remaining))
        return fail("Blob Brush erase failed atomically");
    }
  } else if (touched.empty() && !locked) {
    // On a Drawing Layer the blob goes into the shown cel, or becomes a new cel there.
    HierarchyTarget target{board_id, std::nullopt, board->children.size()};
    DrawingLayerCommands::VectorCelSlot slot;
    auto local = stroke_local;
    if (drawing_layer) {
      target = stroke.target;
      if (const auto prepared = editor_.drawing_layers.prepare_vector_target(candidate, target, slot); !prepared.ok) return prepared;
      const auto parent = candidate.world_matrix(*target.parent);
      const auto to_local = parent ? inverse(*parent) : std::nullopt;
      local = to_local ? transform_canonical_path(stroke_world, *to_local) : nullptr;
      if (!local) return fail("The cel transform cannot be inverted");
    }
    const auto shape = editable_path_from_canonical(*local, make_uuid_v7(), "Blob", {}, std::nullopt, {});
    const auto path = candidate.create_path(target, {}, shape.contours);
    if (path.text().empty() || !candidate.rename_node(path, "Blob")) return fail("Blob creation failed");
    if (const auto placed = editor_.drawing_layers.place_vector_drawing(candidate, path, slot); !placed.ok) return placed;
    const AppearanceTarget appearance{AppearanceOwnerKind::base, path};
    std::vector<Uuid> defaults;
    for (const auto& entry : *candidate.appearance.appearance_entries(appearance)) defaults.push_back(entry.id);
    for (const auto& id : defaults)
      if (!candidate.appearance.delete_appearance_entry(appearance, id)) return fail("Blob appearance failed");
    const auto fill = candidate.appearance.add_appearance_entry(appearance, AppearanceEntryKind::fill);
    if (fill.text().empty() ||
        !candidate.appearance.set_appearance_properties({{appearance, fill}}, {.enabled = true, .color = settings.color}))
      return fail("Blob fill color is invalid");
    result = path;
  } else {
    // The topmost touched shape receives the stroke and keeps its appearance; a
    // locked stroke that misses the selection goes into the primary (or topmost) selected shape.
    std::optional<Touched> receiver;
    if (!touched.empty()) {
      receiver = touched.back();
      touched.pop_back();
    } else {
      const auto& primary = editor_.session_.selection.primary;
      const auto chosen = std::ranges::find_if(candidates, [&](const Candidate& entry) { return primary && entry.id == *primary; });
      const auto topmost = std::ranges::find_if(candidates.rbegin(), candidates.rend(), &Candidate::selected);
      receiver = outline(chosen != candidates.end() ? chosen->id : topmost->id);
      if (!receiver) return fail("Blob Brush cannot paint into the selected shape");
    }
    // Touched shapes with the receiver's plain solid Fill weld into it; others stay as they are.
    std::vector<SharedPath> operands{stroke_world, receiver->shape};
    std::vector<Uuid> absorbed;
    for (const auto& target : touched)
      if (target.color && target.color == receiver->color) {
        operands.push_back(target.shape);
        absorbed.push_back(target.id);
      }
    const auto merged = boolean(std::move(operands), BooleanMode::union_);
    if (!merged || merged->elements.empty()) return fail("Blob Brush could not merge the touched paths");
    if (!replace(*receiver, *merged) || (!absorbed.empty() && !candidate.erase_nodes(absorbed)))
      return fail("Blob Brush merge failed atomically");
    merged_count = absorbed.size() + 1;
    result = receiver->id;
  }

  editor_.session_.document = std::move(candidate);
  if (result && !locked) {
    editor_.session_.selection.ordered = {*result};
    editor_.session_.selection.primary = *result;
    editor_.session_.selection.range_anchor = *result;
  } else {
    auto& ordered = editor_.session_.selection.ordered;
    std::erase_if(ordered, [&](const Uuid& id) { return !editor_.session_.document.node_kind(id); });
    if (editor_.session_.selection.primary && !editor_.session_.document.node_kind(*editor_.session_.selection.primary))
      editor_.session_.selection.primary = ordered.empty() ? std::nullopt : std::optional{ordered.back()};
    editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  }
  editor_.session_.selected_effect.reset();
  editor_.session_.path_components.clear();
  editor_.session_.primary_path_component.reset();
  editor_.evaluate();
  editor_.push_history(settings.erase ? "Blob Brush Erase" : merged_count > 1 ? "Merge Blob Brush" : "Blob Brush", before);
  return {true, {}};
}

// Shift-drag smoothing state: touched outlines as evenly spaced polygons in path
// space, relaxed in place while the brush is held and refit as curves on release.
struct BlobSmoothState final {
  Snapshot before;
  BlobBrushSettings settings;
  Uuid board;
  struct Outline final {
    AffineTransform world, inverse;
    double scale{1.0};  // path units per document unit
    std::vector<std::vector<Point>> contours;
    bool moved{};
  };
  std::unordered_map<std::string, Outline> outlines;
};

namespace {
// Smoothing shrinks small outlines toward a point or a sliver; such a contour
// encloses less than one point spacing squared, or fits within two spacings.
bool collapsed(const std::vector<Point>& contour, double spacing) {
  double area{}, left = contour.front().x, right = left, top = contour.front().y, bottom = top;
  for (std::size_t index = 0; index < contour.size(); ++index) {
    const auto& a = contour[index];
    const auto& b = contour[(index + 1) % contour.size()];
    area += a.x * b.y - b.x * a.y;
    left = std::min(left, a.x); right = std::max(right, a.x);
    top = std::min(top, a.y); bottom = std::max(bottom, a.y);
  }
  return std::abs(area) * 0.5 < spacing * spacing || std::max(right - left, bottom - top) < spacing * 2.0;
}

CanonicalPath polygon_path(const std::vector<std::vector<Point>>& contours) {
  CanonicalPath path;
  for (const auto& contour : contours) {
    if (contour.size() < 3) continue;
    path.elements.push_back({PathVerb::move, {contour.front()}});
    for (std::size_t i = 1; i < contour.size(); ++i) path.elements.push_back({PathVerb::line, {contour[i]}});
    path.elements.push_back({PathVerb::close, {}});
  }
  include_bounds(path);
  return path;
}

bool replace_outline(Document& document, const Uuid& id, const CanonicalPath& shape) {
  const auto* source = document.find_path(id);
  if (!source) return false;
  auto path = editable_path_from_canonical(shape, id, source->name, source->transform, source->parent, {});
  path.visibility = source->visibility;
  path.locks = source->locks;
  path.enabled = source->enabled;
  return document.replace_path(id, std::move(path));
}
}  // namespace

ActionResult PencilCommands::begin_blob_smooth(const BlobBrushSettings& settings) {
  if (blob_smooth_) return fail("Blob Brush smoothing is already active");
  if (!editor_.session_.document.find_artboard(editor_.session_.active_artboard_id))
    return fail("Blob Brush needs an active artboard");
  blob_smooth_ = std::make_shared<BlobSmoothState>(BlobSmoothState{editor_.snapshot(), settings, editor_.session_.active_artboard_id, {}});
  return {true, {}};
}

bool PencilCommands::blob_smoothing() const noexcept { return blob_smooth_ != nullptr; }

std::optional<Color> PencilCommands::blob_fill_color(const Uuid& path) const {
  const auto& document = editor_.session_.document;
  const auto* primitive = document.find_primitive(path);
  return document.find_path(path) || (primitive && editable_primitive(document, *primitive))
      ? blob_color(document, path) : std::nullopt;
}

// Taubin smoothing (a shrinking then an inflating Laplacian step) weighted by a
// soft brush falloff: bumps and wobbles relax without the shape shrinking.
ActionResult PencilCommands::smooth_blob_at(Point world_center) {
  if (!blob_smooth_) return fail("Blob Brush smoothing is not active");
  auto& state = *blob_smooth_;
  auto& document = editor_.session_.document;
  const auto& sampled = editor_.session.evaluated_document();
  const double radius = state.settings.size * 0.5;
  const Rect brush{world_center.x - radius, world_center.y - radius, radius * 2.0, radius * 2.0};
  const bool locked = state.settings.lock_to_selection && !editor_.session_.selection.ordered.empty();
  bool changed{};
  for (const auto& path : document.paths()) {
    const auto* owner_board = document.owning_artboard(path.id);
    if (!owner_board || owner_board->id != state.board || !path.children.empty() ||
        !document.effective_visibility(path.id) || document.effective_lock(path.id, LockScope::hierarchy) ||
        document.effective_lock(path.id, LockScope::full_branch) || point_animated(document, path.id) ||
        !filled(document, path.id) ||
        (locked && !selection_reaches(document, editor_.session_.selection.ordered, path.id)))
      continue;
    auto outline = state.outlines.find(path.id.text());
    if (outline == state.outlines.end()) {
      const auto world = sampled.world_matrix(path.id);
      const auto inverse_world = world ? inverse(*world) : std::nullopt;
      if (!inverse_world) continue;
      const auto local = make_editable_path(path);
      const auto bounds = transform_canonical_path(std::make_shared<const CanonicalPath>(local), *world);
      if (!bounds || !overlaps(bounds->bounds, brush)) continue;
      BlobSmoothState::Outline captured{*world, *inverse_world, 1.0 / std::sqrt(std::max(std::abs(world->a * world->d - world->b * world->c), 1e-12)), {}, false};
      const double spacing = std::max(state.settings.size * 0.04, 0.05) * captured.scale;
      const auto table = geometry::build_arc_length_table(local, EvaluationQuality::final);
      for (std::size_t contour = 0; contour < table.contours.size(); ++contour) {
        const auto count = static_cast<std::size_t>(std::clamp(std::ceil(table.contours[contour].length / spacing), 8.0, 20000.0));
        std::vector<Point> points;
        points.reserve(count);
        for (std::size_t index = 0; index < count; ++index)
          points.push_back(geometry::path_coordinate_at(table, contour, static_cast<double>(index) / static_cast<double>(count)).point);
        captured.contours.push_back(std::move(points));
      }
      outline = state.outlines.emplace(path.id.text(), std::move(captured)).first;
    }
    auto& target = outline->second;
    const auto center = transform_point(target.inverse, world_center);
    const double local_radius = radius * target.scale;
    bool moved{};
    for (auto& contour : target.contours) {
      const std::size_t count = contour.size();
      std::vector<double> weights(count);
      bool inside{};
      for (std::size_t index = 0; index < count; ++index) {
        const double distance = std::hypot(contour[index].x - center.x, contour[index].y - center.y) / local_radius;
        if (distance < 1.0) { weights[index] = (1.0 - distance * distance) * (1.0 - distance * distance); inside = true; }
      }
      if (!inside) continue;
      // Points are spaced 4% of the brush apart; averaging ±6 neighbors reaches a
      // quarter of the brush, so wobbles up to about the brush radius even out.
      // Two Taubin pairs per step.
      constexpr std::size_t reach = 6;
      const auto span = std::min(reach, (count - 1) / 2);
      for (const double factor : {0.5, -0.53, 0.5, -0.53}) {
        const auto source = contour;
        for (std::size_t index = 0; index < count; ++index) {
          if (weights[index] <= 0.0) continue;
          Point sum{};
          for (std::size_t offset = count - span; offset != count + span + 1; ++offset) {
            const auto& neighbor = source[(index + offset) % count];
            sum.x += neighbor.x; sum.y += neighbor.y;
          }
          const double samples = static_cast<double>(2 * span + 1);
          const double amount = factor * weights[index];
          contour[index].x += amount * (sum.x / samples - source[index].x);
          contour[index].y += amount * (sum.y / samples - source[index].y);
        }
      }
      moved = true;
    }
    if (!moved) continue;
    const double spacing = std::max(state.settings.size * 0.04, 0.05) * target.scale;
    std::erase_if(target.contours, [&](const std::vector<Point>& contour) { return collapsed(contour, spacing); });
    if (!replace_outline(document, path.id, polygon_path(target.contours)))
      return fail("Blob Brush could not smooth a path");
    target.moved = changed = true;
  }
  if (changed) editor_.evaluate();
  return {true, {}};
}

ActionResult PencilCommands::commit_blob_smooth() {
  if (!blob_smooth_) return fail("Blob Brush smoothing is not active");
  const auto state = std::move(blob_smooth_);
  bool changed{};
  for (const auto& [id, outline] : state->outlines) {
    if (!outline.moved) continue;
    const Uuid path{id};
    // A path smoothed away entirely is removed, as an erase stroke removes it.
    if (outline.contours.empty()) {
      if (!editor_.session_.document.erase_nodes({path})) {
        editor_.restore(state->before);
        return fail("Blob Brush could not remove a smoothed-away path");
      }
      changed = true;
      continue;
    }
    const auto tolerance = std::clamp(state->settings.size * 0.01, 0.02, 0.25) * outline.scale;
    if (!replace_outline(editor_.session_.document, path, geometry::fit_closed_contours(polygon_path(outline.contours), tolerance))) {
      editor_.restore(state->before);
      return fail("Blob Brush could not refit a smoothed path");
    }
    changed = true;
  }
  if (!changed) return {true, {}};
  auto& selection = editor_.session_.selection;
  std::erase_if(selection.ordered, [&](const Uuid& id) { return !editor_.session_.document.node_kind(id); });
  if (selection.primary && !editor_.session_.document.node_kind(*selection.primary))
    selection.primary = selection.ordered.empty() ? std::nullopt : std::optional{selection.ordered.back()};
  selection.range_anchor = selection.primary;
  editor_.evaluate();
  editor_.push_history("Blob Brush Smooth", state->before);
  return {true, {}};
}

ActionResult PencilCommands::cancel_blob_smooth() {
  if (!blob_smooth_) return {true, {}};
  const auto state = std::move(blob_smooth_);
  if (std::ranges::any_of(state->outlines, [](const auto& entry) { return entry.second.moved; }))
    editor_.restore(state->before);
  return {true, {}};
}
}  // namespace vecto::core
