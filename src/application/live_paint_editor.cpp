#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <unordered_set>

// Live Fill commands (docs/features/fill.md section 6): the Fill tool paints and
// clears faces of a Live Fill group's line art; Expand bakes them into paths.
namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

bool descends_from(const Document& document, Uuid node, const Uuid& ancestor) {
  for (auto cursor = document.parent_of(node); cursor; cursor = document.parent_of(*cursor))
    if (*cursor == ancestor) return true;
  return false;
}

// Filling with a Global swatch links the fill's color to it (docs/features/fill.md
// decision 3); a fill that cannot link keeps its private color.
void link_fill(Document& document, const Uuid& group, const Uuid& fill, const Uuid& swatch) {
  if (!swatch.empty()) (void)document.swatches.link_swatch(swatch, {{group, live_paint_fill_color_property(fill)}});
}
}  // namespace

std::optional<Uuid> PaintLayerCommands::live_paint_target() const {
  const auto& document = editor_.session_.document;
  if (!editor_.session_.document_open || !editor_.session_.selection.primary) return std::nullopt;
  for (std::optional<Uuid> cursor = *editor_.session_.selection.primary; cursor; cursor = document.parent_of(*cursor))
    if (const auto* group = document.find_group(*cursor); group && group->live_paint) return cursor;
  return std::nullopt;
}

std::optional<LivePaintView> PaintLayerCommands::live_paint_view(const Uuid& group) const {
  const auto& evaluated = editor_.session.evaluated_document();
  const auto* intent = evaluated.find_group(group);
  const auto world = evaluated.world_matrix(group);
  const auto to_group = world ? inverse(*world) : std::nullopt;
  if (!intent || !intent->live_paint || !to_group) return std::nullopt;
  // The same line art the evaluator arranges: the group's visible descendants, or,
  // for a Live Fill without children, its parent's output.
  const auto* children = evaluated.children_of(group);
  auto scope = group;
  if (!children || children->empty())
    if (const auto parent = evaluated.parent_of(group); parent && !evaluated.find_artboard(*parent)) scope = *parent;
  std::vector<LivePaintSource> sources;
  std::unordered_set<LivePaintSource, LivePaintSourceHash> seen;
  for (const auto& item : editor_.evaluation_.evaluator().scene().items.view()) {
    if (!item.path || !item.paint_visible || item.paint_raster || item.image_pixels || item.owner == group ||
        item.source == group || (item.owner != scope && !descends_from(evaluated, item.owner, scope))) continue;
    // Another Live Fill's regions and fills are not line art.
    if (const auto* owner = evaluated.find_group(item.owner); owner && owner->live_paint) continue;
    LivePaintSource source{item.owner, item.path, compose(*to_group, item.world_matrix)};
    if (!seen.insert(source).second) continue;
    sources.push_back(std::move(source));
  }
  return LivePaintView{std::make_shared<const LivePaintFaces>(live_paint_faces(sources, intent->live_paint->gap)), *world};
}

ActionResult PaintLayerCommands::paint_live_face(const Uuid& group, Point world, const Color& color, bool clear,
                                                 const Uuid& swatch) {
  const auto view = live_paint_view(group);
  if (!view) return failure("Select a Live Fill group");
  const auto to_group = inverse(view->to_world);
  const auto face = to_group ? live_paint_face_at(*view->faces, transform_point(*to_group, world)) : std::nullopt;
  if (!face) return failure("Click inside an area the line art encloses");
  const auto* intent = editor_.session_.document.find_group(group);
  if (!intent || !intent->live_paint) return failure("Select a Live Fill group");
  if (editor_.session_.document.effective_lock(group, LockScope::full_branch)) return failure("The Live Fill group is locked");
  const auto matched = match_live_paint_fills(intent->live_paint->fills, *view->faces);
  const auto existing = matched[*face];
  if (existing && !clear) {
    // Recoloring is an ordinary color edit, so animated fills key it.
    const auto& fill = intent->live_paint->fills[*existing];
    const AnimationPropertyAddress address{group, live_paint_fill_color_property(fill.id)};
    const auto* link = swatch_link(editor_.session_.document, address);
    if (!swatch.empty() && link && link->swatch == swatch) return {true, {}};
    if (!swatch.empty() && swatch_linkable(editor_.session_.document, address)) {
      Document candidate = editor_.session_.document;
      link_fill(candidate, group, fill.id, swatch);
      const auto before = editor_.snapshot();
      editor_.session_.document = std::move(candidate);
      editor_.evaluate();
      editor_.push_history("Fill", before);
      return {true, {}};
    }
    if (fill.color == color && !link) return {true, {}};
    return editor_.colors.edit_color_values({{{}, group, live_paint_fill_color_property(fill.id), color}}, "Fill");
  }
  if (!existing && clear) return {true, {}};
  if (clear) return remove_live_paint_fill(group, intent->live_paint->fills[*existing].id);
  Document candidate = editor_.session_.document;
  auto value = *candidate.find_group(group);
  const auto& target = view->faces->faces[*face];
  const auto fill_id = make_uuid_v7();
  value.live_paint->fills.push_back({fill_id, color, target.boundary, target.area});
  if (!candidate.replace_group(group, std::move(value))) return failure("Live Fill edit was rejected");
  link_fill(candidate, group, fill_id, swatch);
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Fill", before);
  return {true, {}};
}

// The Fill tool on vector art, in one undo step: a click inside a Live Fill
// group's lines fills that area. Otherwise the selected line art (or, with
// nothing selected, the vector objects under the click) is wrapped in a new Live
// Paint group with `gap`, or moved into the selected empty one, and the area
// under the click is filled. Nothing changes when no closed area is there.
ActionResult PaintLayerCommands::fill_vector_at(Point world, const Color& color, double gap, bool clear, const Uuid& swatch) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Filling requires an idle document");
  const auto& document = editor_.session_.document;
  const auto live_paint_of = [&](const Uuid& id) -> std::optional<Uuid> {
    for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor))
      if (const auto* group = document.find_group(*cursor); group && group->live_paint) return cursor;
    return std::nullopt;
  };
  // Line art under the click: its Live Fill group if it has one, else its top-level object.
  std::vector<Uuid> under;
  std::optional<Uuid> clicked_group;
  for (const auto& item : editor_.evaluation_.evaluator().scene().items.view()) {
    const auto& b = item.transformed_bounds;
    if (!item.path || !item.paint_visible || item.paint_raster || item.image_pixels || world.x < b.x || world.y < b.y ||
        world.x > b.x + b.width || world.y > b.y + b.height || !document.object_of(item.owner))
      continue;
    if (const auto group = live_paint_of(item.owner); group && *group != item.owner) { clicked_group = group; continue; }
    auto root = item.owner;
    while (const auto parent = document.parent_of(root)) root = *parent;
    if (!document.effective_lock(root, LockScope::hierarchy) && std::ranges::find(under, root) == under.end()) under.push_back(root);
  }
  const auto group = live_paint_target();
  if (group && !document.children_of(*group)->empty()) return paint_live_face(*group, world, color, clear, swatch);
  if (!group && clicked_group) return paint_live_face(*clicked_group, world, color, clear, swatch);
  if (clear) return {true, {}};
  std::vector<Uuid> roots;
  // Selected line art; never the empty Live Fill itself, other Live Fill or pixels.
  for (const auto& id : document.hierarchy_roots(editor_.session_.selection.ordered))
    if (id != group && !live_paint_of(id) && !document.raster.find_paint_layer(id) && !document.raster.find_image(id))
      roots.push_back(id);
  if (roots.empty()) roots = under;
  if (roots.empty()) return failure("Click inside vector line art, or select the lines first");
  const auto* board = document.owning_artboard(roots.front());
  if (!board) return failure("The line art has no artboard");
  const auto board_id = board->id;
  const auto before = editor_.snapshot();
  const Document original = document;
  const auto original_selection = editor_.session_.selection;
  Document candidate = document;
  Uuid target;
  if (group) target = *group;
  else {
    const auto parent = candidate.parent_of(roots.front());
    const auto* siblings = parent ? candidate.children_of(*parent) : &candidate.find_artboard(board_id)->children;
    const auto at = std::ranges::find(*siblings, roots.front());
    target = candidate.create_group({board_id, parent, std::size_t(at - siblings->begin())}, {}, "Live Fill");
    auto value = target.text().empty() ? GroupIntent{} : *candidate.find_group(target);
    value.live_paint = LivePaintIntent{};
    value.live_paint->gap = std::clamp(gap, 0.0, kLivePaintMaximumGap);
    if (target.text().empty() || !candidate.replace_group(target, std::move(value))) return failure("Live Fill could not be created");
  }
  if (!candidate.hierarchy.move_hierarchy(roots, {board_id, target, 0}, true)) return failure("The line art could not be moved into Live Fill");
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {{target}, target, target};
  editor_.evaluate();
  const auto view = live_paint_view(target);
  const auto to_group = view ? inverse(view->to_world) : std::nullopt;
  const auto face = to_group ? live_paint_face_at(*view->faces, transform_point(*to_group, world)) : std::nullopt;
  if (!face) {
    editor_.session_.document = original;
    editor_.session_.selection = original_selection;
    editor_.evaluate();
    return failure("No closed area here: raise Gap Size to close the lines");
  }
  auto value = *editor_.session_.document.find_group(target);
  const auto& area = view->faces->faces[*face];
  const auto fill_id = make_uuid_v7();
  value.live_paint->fills.push_back({fill_id, color, area.boundary, area.area});
  if (!editor_.session_.document.replace_group(target, std::move(value))) {
    editor_.session_.document = original;
    editor_.session_.selection = original_selection;
    editor_.evaluate();
    return failure("Live Fill edit was rejected");
  }
  link_fill(editor_.session_.document, target, fill_id, swatch);
  editor_.evaluate();
  editor_.push_history("Fill", before);
  return {true, {}};
}

ActionResult PaintLayerCommands::remove_live_paint_fill(const Uuid& group, const Uuid& fill) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return failure("Removing a fill requires an idle document");
  if (editor_.session_.document.effective_lock(group, LockScope::full_branch)) return failure("The Live Fill group is locked");
  Document candidate = editor_.session_.document;
  const auto* intent = candidate.find_group(group);
  if (!intent || !intent->live_paint) return failure("Select a Live Fill group");
  auto value = *intent;
  if (!std::erase_if(value.live_paint->fills, [&](const LivePaintFillIntent& f) { return f.id == fill; }))
    return failure("The fill no longer exists");
  // Its color track goes with it.
  if (const auto* track = candidate.find_container_animation_track(group, live_paint_fill_color_property(fill)))
    if (!candidate.delete_animation_track(track->id)) return failure("Fill animation could not be removed");
  if (!candidate.replace_group(group, std::move(value))) return failure("Live Fill edit was rejected");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Remove Fill", before);
  return {true, {}};
}

// Expand: every painted face becomes a filled path below the line art, and the
// group becomes an ordinary group. Fill color animation is not carried over.
ActionResult PaintLayerCommands::expand_live_paint(const std::vector<Uuid>& groups) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return failure("Expand requires an idle document");
  Document candidate = editor_.session_.document;
  bool any = false;
  for (const auto& group : groups) {
    const auto* intent = candidate.find_group(group);
    if (!intent || !intent->live_paint) continue;
    if (candidate.effective_lock(group, LockScope::hierarchy)) return failure("The Live Fill group is locked");
    const auto view = live_paint_view(group);
    const auto* board = candidate.owning_artboard(group);
    if (!view || !board) return failure("Live Fill is unavailable");
    const auto board_id = board->id;
    const auto matched = match_live_paint_fills(intent->live_paint->fills, *view->faces);
    const auto fills = intent->live_paint->fills;
    const auto* children = candidate.children_of(group);
    const bool childless = !children || children->empty();
    // A face as an even-odd path at `target`, its points mapped by `to_target` from the group's space.
    const auto bake = [&](const CanonicalPath& face, const HierarchyTarget& target, AffineTransform to_target,
                          const char* name) -> Uuid {
      std::vector<PathContourIntent> contours;
      for (const auto& element : face.elements) {
        if (element.verb == PathVerb::move) contours.push_back({make_uuid_v7(), {}, {}, true});
        if (element.verb == PathVerb::move || element.verb == PathVerb::line)
          contours.back().anchors.push_back({make_uuid_v7(), transform_point(to_target, element.points[0])});
      }
      for (auto& contour : contours)
        for (std::size_t s = 0; s < contour.anchors.size(); ++s) contour.segments.push_back(make_uuid_v7());
      const auto path = candidate.create_path(target, {}, std::move(contours));
      auto* curve = path.text().empty() ? nullptr : candidate.find_path(path);
      if (!curve || !candidate.rename_node(path, name)) return {};
      auto replacement = *curve;
      replacement.even_odd = true;
      return candidate.replace_path(path, std::move(replacement)) ? path : Uuid{};
    };
    // Where baked faces go, and the map from the group's space there. Inside the group they sit
    // under the lines; without children they go directly under the parent they filled, since a
    // generator parent would otherwise consume them.
    const auto& evaluated = editor_.session.evaluated_document();
    HierarchyTarget place{board_id, group, 0};
    AffineTransform to_place{};
    if (childless) {
      const auto parent = candidate.parent_of(group);
      const auto host = parent ? candidate.parent_of(*parent) : std::nullopt;
      const auto* siblings = !parent ? nullptr
          : host ? candidate.children_of(*host) : &candidate.find_artboard(board_id)->children;
      if (!parent || !siblings) return failure("Live Fill is unavailable");
      place = {board_id, host, std::size_t(std::ranges::find(*siblings, *parent) - siblings->begin())};
      const auto host_world = host ? evaluated.world_matrix(*host) : std::optional<AffineTransform>{AffineTransform{}};
      const auto to_host = host_world ? inverse(*host_world) : std::nullopt;
      if (!to_host) return failure("Live Fill is unavailable");
      to_place = compose(*to_host, view->to_world);
    }
    // The region under the Live Fill's position keeps its own Fill and Stroke entries.
    const auto* own_transform = evaluated.transform_of(group);
    const auto* own_appearance = candidate.appearance.appearance_of(group);
    const auto originals = own_appearance ? own_appearance->base_entries : std::vector<AppearanceEntry>{};
    const auto region = live_paint_face_at(*view->faces, own_transform ? own_transform->origin : Point{});
    if (region && !originals.empty()) {
      const auto path = bake(*view->faces->faces[*region].path, place, to_place, "Fill");
      ++place.index;
      auto* entries = path.text().empty() ? nullptr
          : candidate.appearance.mutable_appearance_entries({AppearanceOwnerKind::base, path});
      if (!entries) return failure("Expand could not create the Live Fill region");
      // Copies with fresh IDs: duplicate each entry in the group's stack, then move the copy over.
      entries->clear();
      const AppearanceTarget own{AppearanceOwnerKind::base, group};
      for (const auto& entry : originals) {
        const auto copy = candidate.appearance.duplicate_appearance_entry(own, entry.id, originals.size());
        auto* source = candidate.appearance.mutable_appearance_entries(own);
        if (copy.text().empty() || !source) return failure("Expand could not copy the Live Fill's appearance");
        const auto found = std::ranges::find(*source, copy, &AppearanceEntry::id);
        if (found == source->end()) return failure("Expand could not copy the Live Fill's appearance");
        auto moved = *found;
        source->erase(found);
        candidate.appearance.mutable_appearance_entries({AppearanceOwnerKind::base, path})->push_back(std::move(moved));
      }
    }
    for (std::size_t f = 0; f < matched.size(); ++f) {
      if (!matched[f]) continue;
      const auto path = bake(*view->faces->faces[f].path, place, to_place, "Fill");
      ++place.index;
      if (path.text().empty()) return failure("Expand could not create a fill");
      const AppearanceTarget target{AppearanceOwnerKind::base, path};
      auto* entries = candidate.appearance.mutable_appearance_entries(target);
      if (!entries) return failure("Expand could not paint a fill");
      for (auto& entry : *entries) entry.enabled = false;
      const auto fill = candidate.appearance.add_appearance_entry(target, AppearanceEntryKind::fill, 0);
      AppearanceProperties properties;
      properties.enabled = true;
      properties.color = fills[*matched[f]].color;
      if (fill.text().empty() || !candidate.appearance.set_appearance_properties({{target, fill}}, properties))
        return failure("Expand could not paint a fill");
    }
    auto value = *candidate.find_group(group);
    for (const auto& fill : fills)
      if (const auto* track = candidate.find_container_animation_track(group, live_paint_fill_color_property(fill.id)))
        if (!candidate.delete_animation_track(track->id)) return failure("Fill animation could not be removed");
    for (const auto property : {kLivePaintGap, kLivePaintExpand})
      if (const auto* track = candidate.find_container_animation_track(group, property))
        if (!candidate.delete_animation_track(track->id)) return failure("Live Fill animation could not be removed");
    any = true;
    // Without children nothing is left to group: the baked region replaces it.
    if (childless) {
      if (!candidate.erase_nodes({group})) return failure("Expand was rejected");
      continue;
    }
    // The group's own entries went to the region; a plain group draws none.
    if (const auto* own = candidate.appearance.appearance_of(group)) {
      const auto entries = own->base_entries;
      for (const auto& entry : entries) {
        std::vector<Uuid> keyed;
        for (const auto& track : candidate.container_animation_tracks())
          if (track.owner == group && track.property.starts_with("appearance.") &&
              track.property.find(entry.id.text()) != std::string::npos) keyed.push_back(track.id);
        for (const auto& track : keyed)
          if (!candidate.delete_animation_track(track)) return failure("Live Fill animation could not be removed");
        if (!candidate.appearance.delete_appearance_entry({AppearanceOwnerKind::base, group}, entry.id))
          return failure("Expand was rejected");
      }
    }
    value = *candidate.find_group(group);
    value.live_paint.reset();
    value.name = value.name == "Live Fill" ? "Group" : value.name;
    if (!candidate.replace_group(group, std::move(value))) return failure("Expand was rejected");
  }
  if (!any) return failure("Select a Live Fill group");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.repair_selection();
  editor_.evaluate();
  editor_.push_history("Expand Live Fill", before);
  return {true, {}};
}

}  // namespace vecto::core
