#include "vecto/core/editor_core.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/knife.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
ActionResult fail(std::string message) { return {false, std::move(message)}; }
void renew_topology(PathContourIntent& contour) {
  contour.id = make_uuid_v7();
  for (auto& anchor : contour.anchors) anchor.id = make_uuid_v7();
  for (auto& segment : contour.segments) segment = make_uuid_v7();
}
void transform_contour(PathContourIntent& contour, AffineTransform matrix) {
  for (auto& anchor : contour.anchors) {
    const auto old = anchor.position;
    anchor.position = transform_point(matrix, old);
    const auto handle = [&](std::optional<Point>& value) {
      if (!value) return;
      const auto p = transform_point(matrix, {old.x + value->x, old.y + value->y});
      value = Point{p.x - anchor.position.x, p.y - anchor.position.y};
    };
    handle(anchor.incoming); handle(anchor.outgoing);
  }
}
}  // namespace

ActionResult PencilCommands::commit_knife_contour(PathContourIntent contour,
    std::vector<PathPressureKnot> pressure, const PencilStrokeState& stroke) {
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const auto* drawing_board = candidate.find_artboard(editor_.session_.active_artboard_id);
  if (!drawing_board || !stroke.knife_width) return fail("Knife drawing artboard is unavailable");
  const auto source_world = stroke.projective_screen_to_local && stroke.target.parent
      ? candidate.world_matrix(*stroke.target.parent)
      : std::optional{affine_from(drawing_board->transform)};
  if (!source_world) return fail("Knife drawing plane is unavailable");
  transform_contour(contour, *source_world);
  std::vector<Uuid> targets, knives, sources;
  for (auto target : stroke.knife_targets) {
    for (auto p = std::optional<Uuid>{target}; p; p = candidate.parent_of(*p))
      if (is_knife(candidate, *p)) { target = *p; break; }
    if (std::ranges::find(targets, target) == targets.end()) targets.push_back(target);
  }
  targets = candidate.hierarchy_roots(targets);
  for (const auto& target : targets) {
    const auto* board = candidate.owning_artboard(target);
    if (!board || candidate.effective_lock(target, LockScope::hierarchy) ||
        candidate.effective_lock(target, LockScope::transform)) return fail("Knife target is unavailable or locked");
    (is_knife(candidate, target) ? knives : sources).push_back(target);
  }
  std::optional<Uuid> created;
  if (!sources.empty()) {
    const auto* board = candidate.owning_artboard(sources.front());
    const auto board_id = board->id;
    for (const auto& source : sources)
      if (candidate.owning_artboard(source)->id != board_id) return fail("A Knife cannot wrap sources from different artboards");
    auto parent = candidate.parent_of(sources.front());
    if (!std::ranges::all_of(sources, [&](const auto& id) { return candidate.parent_of(id) == parent; })) parent.reset();
    const auto* siblings = parent ? candidate.children_of(*parent) : &board->children;
    auto insertion = siblings->size();
    for (const auto& source : sources) {
      const auto at = std::ranges::find(*siblings, source);
      if (at != siblings->end()) insertion = std::min(insertion, static_cast<std::size_t>(at - siblings->begin()));
    }
    const auto knife = candidate.create_generate_modifier(GenerateModifierKind::knife, {board_id, parent, insertion});
    if (knife.text().empty() || !editor_.hierarchy.stage_hierarchy_move(candidate, sources, {board_id, knife, 0}, true))
      return fail("Knife wrapping failed atomically");
    created = knife; knives.push_back(knife);
  }
  for (const auto& knife : knives) {
    const auto board_id = candidate.owning_artboard(knife)->id;
    Uuid cutter;
    if (knife != created) {
      const auto paths = knife_cutter_paths(candidate, knife);
      if (candidate.children_of(knife)->size() < 2 || paths.size() != 1)
        return fail("Knife needs source children followed by one editable cutter curve (optionally inside modifiers)");
      cutter = paths.front();
      if (candidate.effective_lock(cutter, LockScope::hierarchy) || candidate.effective_lock(cutter, LockScope::transform))
        return fail("Knife cutter is locked");
    }
    const auto sampled = sampled_document_at_frame(candidate, editor_.timeline_.current_frame, candidate.mutation_revision(), {});
    const auto world = sampled->world_matrix(cutter.text().empty() ? knife : cutter);
    const auto local = world ? inverse(*world) : std::nullopt;
    if (!local) return fail("Knife cutter space cannot be inverted");
    auto next = contour; renew_topology(next);
    if (!cutter.text().empty()) {
      // Append in the sampled cutter space without baking its existing anchors,
      // animation, pressure or shared stroke appearance into new base values.
      transform_contour(next, *local);
      auto path = *candidate.find_path(cutter);
      path.contours.push_back(std::move(next));
      if (!candidate.replace_path(cutter, std::move(path))) return fail("Knife contour append failed");
      continue;
    }
    // A new shared cutter starts in document-world units, independent of zoom
    // and source-parent scale. Subsequent strokes use its existing appearance.
    TransformIntent transform;
    transform.affine = std::array<double, 6>{local->a, local->b, local->c, local->d, local->tx, local->ty};
    cutter = candidate.create_path({board_id, knife, candidate.children_of(knife)->size()}, transform, {std::move(next)}, pressure);
    if (cutter.text().empty() || !candidate.rename_node(cutter, "Cutter")) return fail("Knife cutter creation failed");
    const AppearanceTarget appearance{AppearanceOwnerKind::base, cutter};
    const auto* entries = candidate.appearance.appearance_entries(appearance);
    if (!entries) return fail("Knife stroke appearance is unavailable");
    const auto entry = std::ranges::find(*entries, AppearanceEntryKind::stroke, &AppearanceEntry::kind);
    if (entry == entries->end()) return fail("Knife stroke appearance is unavailable");
    AppearanceProperties properties; properties.stroke_width = *stroke.knife_width;
    if (entry->stroke_width != *stroke.knife_width &&
        !candidate.appearance.set_appearance_properties({{appearance, entry->id}}, properties)) return fail("Knife gap width is invalid");
  }
  if (knives.empty()) return fail("Select artwork or a Knife before drawing a cut");
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = knives; editor_.session_.selection.primary = knives.back(); editor_.session_.selection.range_anchor = knives.back();
  editor_.session_.selected_effect.reset(); editor_.session_.path_components.clear(); editor_.session_.primary_path_component.reset();
  editor_.evaluate(); editor_.push_history("Draw Knife Cut", before);
  return {true, {}};
}
}  // namespace vecto::core
