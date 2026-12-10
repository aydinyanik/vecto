#include "xsheet_layout.hpp"
#include "drawing_cel_label.hpp"
#include "timeline_label_colors.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
constexpr int kNotesWidth = 120, kDrawingWidth = 96, kDialogueWidth = 64, kCameraWidth = 46;
}  // namespace

const std::vector<XsheetColumn>& XsheetColumns::get(core::EditorServices& editor) {
  const auto& document = editor.session.document();
  const auto* board = document.find_artboard(editor.session.active_artboard_id());
  const bool whole = editor.timeline.timeline_filter() == core::TimelineFilter::document;
  const auto* edited = core::animation_clip_source_edit(document);
  Stamp stamp{document.mutation_revision(), editor.session.selection_intent_generation(), editor.session.document_session_generation(),
              editor.session.selection().ordered, board ? board->id : core::Uuid{}, whole, edited ? edited->id : core::Uuid{}};
  if (stamp_ == stamp) return columns_;
  stamp_ = std::move(stamp);
  ++generation_;
  columns_.clear();
  if (!board) return columns_;
  // Columns follow the hierarchy in both scopes, so dragging a header reorders them.
  std::vector<core::Uuid> layers;
  const auto selected = editor.drawing_layers.selected_drawing_layers();
  const auto visit = [&](auto&& self, const core::Uuid& id) -> void {
    // Edit Source shows only the layers whose drawings the edited clip carries, on its own frames.
    const bool shown = edited ? core::drawing_sheet_edits_source(document, id)
                              : whole || std::ranges::find(selected, id) != selected.end();
    if (drawing_layer(document, id) && shown) layers.push_back(id);
    if (const auto* children = document.children_of(id)) for (const auto& child : *children) self(self, child);
  };
  for (const auto& child : board->children) visit(visit, child);
  int x = 0;
  const auto add = [&](XsheetKind kind, const core::Uuid& owner, const core::Uuid& source, int width) {
    columns_.push_back({kind, owner, source, x, width, {}, {}, kind == XsheetKind::drawing ? timeline_object_color(owner) : QColor{}});
    x += width;
  };
  add(XsheetKind::notes, board->id, {}, kNotesWidth);
  for (const auto& layer : layers) {
    add(XsheetKind::drawing, layer, {}, kDrawingWidth);
    if (const auto& chart = drawing_layer(document, layer)->drawing_sheet->mouth_chart;
        chart && !chart->dialogue.text().empty() && core::is_dialogue_source(document, chart->dialogue))
      add(XsheetKind::dialogue, layer, chart->dialogue, kDialogueWidth);
  }
  if (board->output_camera && document.object_of(*board->output_camera)) add(XsheetKind::camera, *board->output_camera, {}, kCameraWidth);
  // Key marks: in Edit Source the source's keys on its own frames, each on the object it is bound to.
  std::vector<core::AnimationTrack> source_tracks;
  if (edited)
    if (const auto* source = document.find_animation_source(edited->source))
      for (auto track : source->tracks)
        if (const auto* binding = core::animation_clip_binding_for_slot(*edited, track.owner)) {
          track.owner = binding->target;
          source_tracks.push_back(std::move(track));
        }
  for (const auto& track : edited ? source_tracks : document.container_animation_tracks()) {
    // Style and node-group tracks animate the objects that use them.
    for (const auto& affected : core::animation_affected_owners(document, track.owner))
      for (auto owner = std::optional(affected); owner; owner = document.parent_of(*owner)) {
        const auto column = std::ranges::find_if(columns_, [&](const XsheetColumn& c) {
          return c.owner == *owner && (c.kind == XsheetKind::drawing || c.kind == XsheetKind::camera);
        });
        if (column == columns_.end()) continue;
        for (const auto& key : track.keys)
          (track.enabled ? column->keys : column->disabled_keys).insert(std::int32_t(std::floor(key.frame + core::kAnimationKeyFrameGap)));
      }
  }
  return columns_;
}

core::ActionResult move_xsheet_column(core::EditorServices& editor, const core::Uuid& layer, const core::Uuid& target) {
  const auto& document = editor.session.document();
  const auto parent = document.parent_of(layer);
  const auto* board = document.owning_artboard(target);
  if (!board || parent != document.parent_of(target))
    return {false, "Columns reorder within their group; move a layer to another group in the Object Manager"};
  const auto& siblings = parent ? *document.children_of(*parent) : board->children;
  const auto to = std::size_t(std::ranges::find(siblings, target) - siblings.begin());
  const auto from = std::size_t(std::ranges::find(siblings, layer) - siblings.begin());
  const auto previous = editor.session.selection().ordered;
  const auto primary = editor.session.selection().primary;
  // The index is a gap counted before the layer leaves it: after the target when moving right.
  auto result = editor.hierarchy.move_hierarchy({layer}, {board->id, parent, from < to ? to + 1 : to, true});
  // The move selects the layer alone; the Selection scope keeps its columns, outside history.
  if (result.ok && editor.timeline.timeline_filter() != core::TimelineFilter::document)
    if (const auto restored = editor.session.set_selection(previous, primary, false); !restored.ok) result = restored;
  return result;
}

}  // namespace vecto::ui::windows
