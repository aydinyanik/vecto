#include "path_pattern_panel.hpp"
#include "product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include <unordered_set>

namespace vecto::ui::windows {
void ProductCanvas::show_pattern_selection() {
  if (pattern_selection_panel_) { pattern_selection_panel_->raise(); pattern_selection_panel_->activateWindow(); return; }
  if (editor_.session.transaction_active()) {
    status_changed_(QStringLiteral("Finish the current drawing gesture before Pattern Select.")); return;
  }
  const auto* path = corner_tool_active_ ? corner_edit_path()
      : editor_.session.selection().primary
          ? editor_.session.displayed_document().find_path(*editor_.session.selection().primary) : nullptr;
  if (!path || editor_.session.selection().ordered.size() != 1) {
    status_changed_(QStringLiteral("Select one editable Curve to use Pattern Select.")); return;
  }
  const auto snapshot = *path;
  if (!corner_tool_active_ && !node_tool_active_ && !pen_tool_active_ && !pencil_tool_active_)
    activate_node_tool();
  const auto object_selection = editor_.session.selection().ordered;
  const bool corner_preview = corner_tool_active_ && primitive_corner_preview_.has_value();
  const auto tag = editor_.point_tags.selected_point_selection_tag();
  const bool editing_tag = editor_.point_tags.point_tag_editing();
  auto original = corner_tool_active_ ? corner_selected_components() : editor_.session.selected_path_components();
  const auto original_components = original;
  const auto original_members = editing_tag ? editor_.point_tags.active_point_selection_tag()->members : std::vector<core::Uuid>{};
  if (editing_tag) {
    original.clear();
    const auto* active_tag = editor_.point_tags.active_point_selection_tag();
    for (const auto& contour : snapshot.contours) for (const auto& anchor : contour.anchors)
      if (active_tag->contains(anchor.id)) original.push_back({snapshot.id, contour.id, anchor.id, core::PathComponent::anchor});
  }
  const auto primary = selected_path_component_ ? std::optional{selected_path_component_->anchor}
      : editor_.session.primary_path_component() ? std::optional{editor_.session.primary_path_component()->anchor} : std::nullopt;
  const QPointer<ProductCanvas> self(this);
  const auto valid = [self, snapshot, object_selection, corner_preview, editing_tag, tag, original_components, original_members] {
    if (!self || self->editor_.session.transaction_active() || self->editor_.session.selection().ordered != object_selection ||
        self->editor_.point_tags.selected_point_selection_tag() != tag ||
        self->editor_.point_tags.point_tag_editing() != editing_tag) return false;
    if ((corner_preview ? self->corner_selected_components() : self->editor_.session.selected_path_components()) != original_components)
      return false;
    if (editing_tag && self->editor_.point_tags.active_point_selection_tag()->members != original_members) return false;
    const auto* current = corner_preview ? self->corner_edit_path()
        : self->editor_.session.displayed_document().find_path(snapshot.id);
    return current && current->id == snapshot.id && current->contours == snapshot.contours;
  };
  auto* panel = new PathPatternPanel(snapshot, std::move(original), primary, {
      .preview = [self](const auto& components) {
        if (self) { self->pattern_selection_preview_ = components; self->submit_scene_and_overlays(); }
      },
      .finish = [self, corner_preview](bool apply, const auto& components) {
        if (!self) return;
        self->pattern_selection_preview_.reset();
        self->pattern_selection_panel_.clear();
        if (apply) {
          if (corner_preview && self->primitive_corner_preview_) {
            self->primitive_corner_preview_->selected = components;
            self->selected_path_component_ = components.empty() ? std::nullopt
                : std::optional<PathComponentHit>{{components.back().contour, components.back().anchor, core::PathComponent::anchor}};
          } else {
            const auto result = self->editor_.paths.replace_path_selection(components);
            if (!result.ok) self->failed_(QString::fromStdString(result.message));
            const auto& primary_component = self->editor_.session.primary_path_component();
            self->selected_path_component_ = primary_component
                ? std::optional<PathComponentHit>{{primary_component->contour, primary_component->anchor, primary_component->component}}
                : std::nullopt;
          }
          self->changed_();
        }
        self->submit_scene_and_overlays();
      },
      .valid = valid,
      .repaint_canvas = [self] { if (self) self->submit_scene_and_overlays(); }
    }, this);
  pattern_selection_panel_ = panel;
  panel->open_at_canvas();
}
} // namespace vecto::ui::windows
