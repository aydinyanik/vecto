#include "vecto/core/automation_strokes.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

// API-012: Pencil strokes from explicit samples, Clean Up Path, Recognize Shapes, pressure profiles
// and the Brushes panel's Apply over explicit IDs (docs/slices/API-012-strokes.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
bool within(double value, double low, double high) { return std::isfinite(value) && value >= low && value <= high; }
const AppearanceEntry* top_stroke(const std::vector<AppearanceEntry>* entries) {
  // The Brushes panel's rule: the topmost enabled Stroke, else the topmost Stroke.
  if (!entries) return nullptr;
  for (auto it = entries->rbegin(); it != entries->rend(); ++it)
    if (it->kind == AppearanceEntryKind::stroke && it->enabled) return &*it;
  for (auto it = entries->rbegin(); it != entries->rend(); ++it)
    if (it->kind == AppearanceEntryKind::stroke) return &*it;
  return nullptr;
}
Refusal sample_refusal(const StrokeEditRequest& request) {
  if (request.samples.size() < 2 || request.samples.size() > kStrokeSamples)
    return LifecycleRefusal{"limit_exceeded", "A stroke has 2 to 128 samples"};
  if (!within(request.zoom, 0.01, 256.0)) return invalid("zoom must be between 0.01 and 256");
  if (!within(request.smoothing, 0.0, 100.0)) return invalid("smoothing must be between 0 and 100");
  const bool timed = request.samples.front().time.has_value();
  double last = 0.0;
  for (const auto& sample : request.samples) {
    if (!std::isfinite(sample.position.x) || !std::isfinite(sample.position.y)) return invalid("Positions must be finite");
    if (sample.pressure && !within(*sample.pressure, 0.0, 1.0)) return invalid("pressure must be between 0 and 1");
    if (!within(sample.tilt_x, -1.0, 1.0) || !within(sample.tilt_y, -1.0, 1.0) || !within(sample.roll, -1.0, 1.0))
      return invalid("tilt and roll are normalized between -1 and 1");
    if (sample.time.has_value() != timed) return invalid("Give time on every sample or on none");
    if (sample.time) {
      if (!within(*sample.time, last, 1e9)) return invalid("time must be finite, nonnegative and nondecreasing");
      last = *sample.time;
    }
  }
  return std::nullopt;
}
}  // namespace

StrokeEditReceipt AutomationCommands::edit_strokes(const AutomationState& expected, const StrokeEditRequest& request) {
  auto& session = editor_.session_;
  auto& tools = editor_.tools_;
  StrokeEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (editor_.pencil.blob_smoothing() || editor_.pencil.twirling())
    return finish(LifecycleRefusal{"busy", "Finish the active Blob Brush or Twirl gesture first"});
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  const auto resolve = [&](const std::string& text) -> std::optional<Uuid> {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { receipt.refused.push_back({text, {}, "not_found"}); return std::nullopt; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({text, {}, "duplicate"}); return std::nullopt; }
    ids.push_back(found->second);
    return found->second;
  };
  const auto refuse = [&](const Uuid& id, const char* code) { receipt.refused.push_back({std::string(id.text()), {}, code}); };
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  // A Curve owner that is not transform-locked (cleanup, pressure, sculpt).
  const auto curve = [&](const std::string& text) -> const PathIntent* {
    const auto id = resolve(text);
    if (!id) return nullptr;
    const auto* path = document.find_path(*id);
    if (!path) refuse(*id, "not_applicable");
    else if (document.effective_lock(*id, LockScope::transform)) { refuse(*id, "locked"); return nullptr; }
    return path;
  };
  const auto targets = [&](std::size_t least) -> bool {
    if (request.targets.size() < least || request.targets.size() > kStrokeTargets) return false;
    for (const auto& text : request.targets)
      if (const auto id = resolve(text); id && document.effective_lock(*id, LockScope::selection)) refuse(*id, "locked");
    return true;
  };
  const auto kind = request.kind;
  const auto selection = session.selection;
  const auto components = session.path_components;
  const auto primary_component = session.primary_path_component;
  const auto history = session.history_revision;
  std::unordered_set<Uuid> before;
  for (const auto& id : document.visible_order()) before.insert(id);
  // The desktop command acts on the selection: the targets become its context (API-008's pattern).
  const auto context = [&](const std::vector<Uuid>& selected) {
    session.selection.ordered = selected;
    session.selection.primary = selected.empty() ? std::nullopt : std::optional{selected.back()};
    session.selection.range_anchor = session.selection.primary;
    session.selection.view_nodes.clear();
  };

  ActionResult result{true, {}};
  switch (kind) {
    case StrokeEditKind::draw: {
      if (auto refusal = sample_refusal(request)) return finish(std::move(refusal));
      const auto mode = request.mode;
      if ((mode == StrokeMode::knife || mode == StrokeMode::blob) && request.brush)
        return finish(invalid("Knife and Blob Brush strokes take no brush"));
      if (mode == StrokeMode::sculpt) {
        if (!request.sculpt) return finish(invalid("A Sculpt stroke names its sculpt segment"));
        if (!within(request.sculpt->parameter, 0.001, 0.999)) return finish(invalid("parameter must be between 0.001 and 0.999"));
      }
      if ((mode == StrokeMode::pencil || mode == StrokeMode::sculpt) && !request.targets.empty())
        return finish(invalid("Only Knife and Blob Brush strokes take targets"));
      if (mode == StrokeMode::knife && !within(request.knife_width, 0.0, 1e6))
        return finish(invalid("knife_width must be between 0 and 1000000"));
      if (mode == StrokeMode::blob) {
        const auto& blob = request.blob;
        const auto& c = blob.color;
        if (!within(blob.size, 1e-6, 1e6)) return finish(invalid("Blob Brush size must be greater than 0 and at most 1000000"));
        if (!within(c.red, 0, 1) || !within(c.green, 0, 1) || !within(c.blue, 0, 1) || !within(c.alpha, 0, 1))
          return finish(invalid("Blob Brush color components are between 0 and 1"));
        if (blob.lock_to_selection && request.targets.empty()) return finish(invalid("lock_to_selection needs targets"));
      }
      if ((mode == StrokeMode::knife && !targets(1)) || (mode == StrokeMode::blob && !targets(0)))
        return finish(LifecycleRefusal{"limit_exceeded", "Name up to 16 targets (a Knife cuts at least one)"});
      std::optional<PencilSculptTarget> sculpt;
      if (mode == StrokeMode::sculpt) {
        const auto* path = curve(request.sculpt->owner);
        if (!receipt.refused.empty()) return refused();
        const auto contour = std::ranges::find_if(path->contours, [&](const PathContourIntent& c) {
          return c.id.text() == request.sculpt->contour;
        });
        if (contour == path->contours.end())
          return finish(LifecycleRefusal{"unknown_contour", "The Curve has no contour " + request.sculpt->contour});
        const auto segment = std::ranges::find_if(contour->segments, [&](const Uuid& s) { return s.text() == request.sculpt->segment; });
        if (segment == contour->segments.end())
          return finish(LifecycleRefusal{"unknown_segment", "The contour has no segment " + request.sculpt->segment});
        sculpt = PencilSculptTarget{path->id, contour->id, *segment, request.sculpt->parameter};
      }
      if (!receipt.refused.empty()) return refused();
      std::optional<AppearanceEntry> brush;
      if (request.brush) {
        brush.emplace();
        if (auto refusal = stroke_brush(*request.brush, *brush)) return finish(std::move(refusal));
      }
      // Samples in screen space at `zoom`; the board maps artboard coordinates to world.
      AffineTransform to_world{};
      if (request.space == StrokeSpace::artboard) {
        const auto* board = document.find_artboard(session.active_artboard_id);
        if (!board) return finish(LifecycleRefusal{"operation_failed", "There is no active artboard"});
        to_world = affine_from(board->transform);
      }
      const double zoom = request.zoom;
      std::vector<geometry::PencilSample> samples;
      for (const auto& input : request.samples) {
        const auto world = transform_point(to_world, input.position);
        geometry::PencilSample sample{{world.x * zoom, world.y * zoom}, input.pressure.value_or(1.0),
                                      input.pressure.has_value(), input.tilt_x, input.tilt_y};
        sample.roll = input.roll;
        sample.timestamp = input.time.value_or(0.0);
        // The canvas capture's velocity: screen distance over elapsed time.
        if (!samples.empty() && input.time)
          sample.velocity = std::clamp(std::hypot(sample.position.x - samples.back().position.x,
                                                  sample.position.y - samples.back().position.y) /
                                           std::max(.001, sample.timestamp - samples.back().timestamp), 0., 1000000.);
        samples.push_back(sample);
      }
      // The brush and Pencil flag hold for this call only; the desktop's tool state is restored.
      const auto saved_brush = tools.drawing_brush;
      const bool saved_active = tools.pencil_active;
      if (mode == StrokeMode::knife || mode == StrokeMode::blob) context(ids);
      tools.pencil_active = true;
      result = editor_.pencil.set_drawing_brush(brush);
      const AffineTransform screen_to_world{1.0 / zoom, 0.0, 0.0, 1.0 / zoom, 0.0, 0.0};
      if (result.ok)
        result = editor_.pencil.begin_pencil_stroke(samples.front(), screen_to_world, request.smoothing,
            request.close && mode == StrokeMode::pencil, sculpt,
            mode == StrokeMode::knife ? std::optional{request.knife_width} : std::nullopt,
            mode == StrokeMode::blob ? std::optional{request.blob} : std::nullopt);
      if (result.ok) result = editor_.pencil.append_pencil_samples({samples.begin() + 1, samples.end()});
      if (result.ok) result = editor_.pencil.commit_pencil_stroke();
      if (tools.pencil_stroke) (void)editor_.pencil.cancel_pencil_stroke();  // nothing stays half-drawn
      tools.drawing_brush = saved_brush;
      tools.pencil_active = saved_active;
      // The step's snapshots hold the caller's Pencil flag, so undo/redo never switches tools.
      if (session.history_revision != history && !session.undo.empty())
        session.undo.back().before.pencil_active = session.undo.back().after.pencil_active = saved_active;
      break;
    }
    case StrokeEditKind::brush: {
      if (request.entries.empty() || request.entries.size() > kStrokeTargets)
        return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"});
      if (!request.brush) return finish(invalid("Name the brush"));
      std::vector<AppearanceEntrySelection> selected;
      bool needs_stroke{}, explicit_entry{};
      for (const auto& spec : request.entries) {
        const auto id = resolve(spec.target);
        if (!id) continue;
        if (document.raster.find_paint_layer(*id) || !document.appearance.appearance_of(*id)) { refuse(*id, "not_applicable"); continue; }
        const AppearanceTarget target{AppearanceOwnerKind::base, *id};
        const auto* entries = document.appearance.appearance_entries(target);
        if (!spec.entry.empty()) {
          explicit_entry = true;
          const auto found = entries ? std::ranges::find_if(*entries, [&](const AppearanceEntry& e) {
            return e.kind == AppearanceEntryKind::stroke && e.id.text() == spec.entry;
          }) : std::vector<AppearanceEntry>::const_iterator{};
          if (!entries || found == entries->end())
            return finish(LifecycleRefusal{"unknown_entry", "The target has no Stroke entry " + spec.entry});
          selected.push_back({target, found->id});
        } else if (const auto* stroke = top_stroke(entries)) {
          selected.push_back({target, stroke->id});
        } else {
          needs_stroke = true;
        }
      }
      if (!receipt.refused.empty()) return refused();
      if (needs_stroke && explicit_entry) return finish(invalid("Name entries only when every target has a Stroke"));
      AppearanceEntry brush;
      if (auto refusal = stroke_brush(*request.brush, brush)) return finish(std::move(refusal));
      if (needs_stroke) {
        // The panel's selection route adds a Stroke where there is none.
        context(ids);
        result = editor_.pencil.apply_brush(brush, {}, request.keep_width);
      } else {
        result = editor_.pencil.apply_brush(brush, selected, request.keep_width);
      }
      break;
    }
    case StrokeEditKind::cleanup: {
      if (request.anchors.size() > kPathAnchors) return finish(LifecycleRefusal{"limit_exceeded", "At most 64 anchors"});
      const auto* path = curve(request.owner);
      if (!receipt.refused.empty()) return refused();
      if (!within(request.amount, 0.0, 100.0)) return finish(invalid("amount must be between 0 and 100"));
      if (request.corner_angle && !within(*request.corner_angle, 1.0, 179.0))
        return finish(invalid("corner_angle must be between 1 and 179"));
      if (!within(request.zoom, 0.01, 256.0)) return finish(invalid("zoom must be between 0.01 and 256"));
      std::vector<PathComponentRef> refs;
      for (const auto& spec : request.anchors) {
        const auto contour = std::ranges::find_if(path->contours, [&](const PathContourIntent& c) { return c.id.text() == spec.contour; });
        if (contour == path->contours.end())
          return finish(LifecycleRefusal{"unknown_contour", "The Curve has no contour " + spec.contour});
        const auto anchor = std::ranges::find_if(contour->anchors, [&](const PathAnchorIntent& a) { return a.id.text() == spec.anchor; });
        if (anchor == contour->anchors.end())
          return finish(LifecycleRefusal{"unknown_anchor", "The contour has no anchor " + spec.anchor});
        PathComponentRef ref{path->id, contour->id, anchor->id, PathComponent::anchor};
        if (std::ranges::find(refs, ref) != refs.end()) return finish(invalid("An anchor is listed twice"));
        refs.push_back(ref);
      }
      const auto world = document.world_matrix(path->id);
      if (!world) return finish(LifecycleRefusal{"operation_failed", "The Curve has no world matrix"});
      const AffineTransform to_screen{request.zoom, 0.0, 0.0, request.zoom, 0.0, 0.0};
      // The named anchors (or none: the whole Curve) are the cleanup's anchor selection.
      session.path_components = refs;
      session.primary_path_component = refs.empty() ? std::nullopt : std::optional{refs.front()};
      result = editor_.pencil.cleanup_pencil_path(path->id, request.amount, compose(to_screen, *world), request.corner_angle);
      break;
    }
    case StrokeEditKind::recognize: {
      if (!targets(1)) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"});
      for (const auto& id : ids)
        if (!document.find_path(id)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::transform) || document.effective_lock(id, LockScope::hierarchy))
          refuse(id, "locked");
      if (!receipt.refused.empty()) return refused();
      context(ids);
      result = editor_.pencil.recognize_pencil_primitives();
      break;
    }
    case StrokeEditKind::pressure: {
      if (request.knots.size() > kStrokePressureKnots) return finish(LifecycleRefusal{"limit_exceeded", "At most 128 pressure knots"});
      const auto* path = curve(request.owner);
      if (!receipt.refused.empty()) return refused();
      if (path->pressure_profile == request.knots) { receipt.committed = true; return finish(); }
      result = editor_.pencil.set_path_pressure_profile(path->id, request.knots);
      if (!result.ok) return finish(invalid(result.message));  // the document validates the profile
      break;
    }
  }

  const bool recorded = session.history_revision != history;
  if (!result.ok || !recorded) {
    // A refused command, or one that changed nothing: the caller's selection stays.
    session.selection = selection;
    session.path_components = components;
    session.primary_path_component = primary_component;
    if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
    receipt.committed = true;
    return finish();
  }
  if (session.selection != selection || session.path_components != components) ++session.selection_intent_generation;
  for (const auto& id : session.document.visible_order())
    if (!before.contains(id)) receipt.created.push_back(id);
  receipt.committed = true;
  receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.message = result.message;
  receipt.selection = session.selection.ordered;
  receipt.components = session.path_components;
  return finish();
}

}  // namespace vecto::core
