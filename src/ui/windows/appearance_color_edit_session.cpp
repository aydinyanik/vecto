#include "appearance_color_edit_session.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/appearance_commands.hpp"

namespace vecto::ui::windows {

AppearanceColorEditSession::AppearanceColorEditSession(core::EditorServices& editor, SelectionProvider selections,
                           Completed completed, std::function<void()> previewed,
                           std::function<void()> canceled,
                           std::function<void(QString)> failed)
  : editor_(editor), selections_(std::move(selections)), completed_(std::move(completed)),
      previewed_(std::move(previewed)), canceled_(std::move(canceled)),
      failed_(std::move(failed)) {}

std::vector<core::AnimationPropertyAddress> AppearanceColorEditSession::animationAddresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto selections=entries_.empty() ? (selections_ ? selections_() :
      std::vector<core::AppearanceEntrySelection>{}) : entries_;
  for(const auto& selection:selections) {
    core::AnimationPropertyAddress address{selection.target.id,
        core::appearance_color_animation_property(selection.entry)};
    if(core::animatable_property_type(editor_.session.document(),address.owner,address.property) &&
        std::ranges::find(result,address)==result.end()) result.push_back(std::move(address));
  }
  return result;
}

bool AppearanceColorEditSession::begin() {
  if (editor_.session.transaction_active()) return false;
  changed_ = false;
  entries_ = selections_ ? selections_() : std::vector<core::AppearanceEntrySelection>{};
  if (entries_.empty()) return false;
  const auto begun = editor_.session.begin_transaction("Set Appearance Color");
  if (!begun.ok) { entries_.clear(); fail(begun); return false; }
  start_revision_ = editor_.session.document().mutation_revision();
  std::vector<core::AppearanceEntrySelection> disabled;
  for (const auto& selection : entries_) {
    const auto* entries = editor_.session.document().appearance.appearance_entries(selection.target);
    const auto found = entries ? std::ranges::find(*entries, selection.entry,
                                                   &core::AppearanceEntry::id)
                               : std::vector<core::AppearanceEntry>::const_iterator{};
    if (entries && found != entries->end() && !found->enabled) disabled.push_back(selection);
  }
  if (!disabled.empty()) {
    core::AppearanceProperties enabled; enabled.enabled = true;
    const auto result = editor_.appearance.set_appearance_properties(disabled, enabled);
    if (!result.ok) {
      entries_.clear(); (void)editor_.session.cancel_transaction(); fail(result); return false;
    }
    changed_ = true;
  }
  return true;
}

void AppearanceColorEditSession::preview(core::Color color) {
  if (entries_.empty()) return;
  if (!editor_.session.transaction_active()) {
    entries_.clear();
    if (canceled_) canceled_();
    return;
  }
  bool changes_color{};
  for (const auto& selection : entries_) {
    const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(selection.target);
    const auto found = entries ? std::ranges::find(*entries, selection.entry,
                                                   &core::AppearanceEntry::id)
                               : std::vector<core::AppearanceEntry>::const_iterator{};
    if (entries && found != entries->end() && found->color != color) {
      changes_color = true;
      break;
    }
  }
  if (!changes_color) return;
  core::AppearanceProperties properties; properties.color = color;
  const auto result = editor_.appearance.set_appearance_properties(entries_, properties);
  if (!result.ok) { cancel(); fail(result); return; }
  changed_ = true;
  if (previewed_) previewed_();
}

void AppearanceColorEditSession::commit() {
  if (entries_.empty()) return;
  if (!editor_.session.transaction_active()) {
    entries_.clear();
    if (canceled_) canceled_();
    return;
  }
  entries_.clear();
  if (!changed_ && editor_.session.document().mutation_revision() == start_revision_) {
    (void)editor_.session.cancel_transaction();
    if (canceled_) canceled_();
    return;
  }
  changed_ = false;
  const auto result = editor_.session.commit_transaction();
  if (completed_) completed_(result);
}

void AppearanceColorEditSession::cancel() {
  entries_.clear();
  changed_ = false;
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  if (canceled_) canceled_();
}

void AppearanceColorEditSession::fail(const core::ActionResult& result) {
  if (failed_) failed_(QString::fromStdString(result.message));
}

const std::vector<core::GradientStop>* ramp_of(const core::AppearanceEntry& entry, bool& path) {
  if (entry.kind == core::AppearanceEntryKind::fill && entry.material.type != core::FillMaterialType::solid &&
      entry.material.type != core::FillMaterialType::unknown && !entry.material.stops.empty()) {
    path = false;
    return &entry.material.stops;
  }
  if (entry.kind == core::AppearanceEntryKind::stroke && entry.path_length_material &&
      entry.path_length_material->enabled &&
      entry.path_length_material->kind != core::PathLengthMaterialKind::unknown &&
      !entry.path_length_material->stops.empty()) {
    path = true;
    return &entry.path_length_material->stops;
  }
  return nullptr;
}

}  // namespace vecto::ui::windows
