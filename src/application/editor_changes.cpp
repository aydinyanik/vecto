#include "vecto/core/editor_changes.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {

bool EditorChangeSet::owner_changed(const Uuid& owner) const {
  return !owners_ || std::ranges::find(*owners_, owner) != owners_->end();
}

bool EditorChangeSet::value_changed(const PropertyBinding& binding, const Uuid& owner) const {
  if (reset) return true;
  if (!binding || !document) return false;
  return bound_value(binding, before_, owner) != bound_value(binding, after_, owner);
}

EditorChangeSet EditorChangeTracker::peek(const EditorServices& editor) const {
  EditorChangeSet changes;
  const auto& document = editor.session.document();
  const auto& selection = editor.session.selection();
  changes.reset = !taken_ || session_ != editor.session.document_session_generation() ||
                  document_.id() != document.id();
  const bool restored = restore_ != editor.session.document_restore_generation();
  changes.topology = changes.reset || restored ||
                     document_.structural_revision() != document.structural_revision();
  changes.document = changes.reset || restored ||
                     document_.mutation_revision() != document.mutation_revision();
  changes.selection = changes.reset || selection_ != selection.ordered || primary_ != selection.primary;
  changes.subselection = changes.reset || selected_effect_ != editor.session.selected_effect() ||
                         graph_nodes_ != editor.session.selected_graph_nodes() ||
                         audio_fx_ != editor.images.selected_audio_fx() ||
                         point_tag_ != editor.point_tags.selected_point_selection_tag() ||
                         constraint_tags_ != editor.constraints.selected_tags();
  changes.active_artboard = changes.reset || artboard_ != editor.session.active_artboard_id();
  changes.time = changes.reset || frame_ != editor.timeline.current_frame();
  if (!changes.document) {
    changes.owners_.emplace();
    return changes;
  }
  // A restored snapshot can share revision numbers with the history it left,
  // so only an unbroken lineage may use the change log.
  if (!changes.reset && !restored)
    if (auto since = document.changes_since(document_.mutation_revision())) {
      changes.owners_ = std::move(since->nodes);
      changes.unattributed_ = since->unattributed;
    }
  changes.before_ = document_;
  changes.after_ = document;
  return changes;
}

EditorChangeSet EditorChangeTracker::take(const EditorServices& editor) {
  auto changes = peek(editor);
  const auto& selection = editor.session.selection();
  taken_ = true;
  document_ = editor.session.document();
  session_ = editor.session.document_session_generation();
  restore_ = editor.session.document_restore_generation();
  selection_ = selection.ordered;
  primary_ = selection.primary;
  selected_effect_ = editor.session.selected_effect();
  graph_nodes_ = editor.session.selected_graph_nodes();
  audio_fx_ = editor.images.selected_audio_fx();
  point_tag_ = editor.point_tags.selected_point_selection_tag();
  constraint_tags_ = editor.constraints.selected_tags();
  artboard_ = editor.session.active_artboard_id();
  frame_ = editor.timeline.current_frame();
  return changes;
}

}  // namespace vecto::core
