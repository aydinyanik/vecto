#include "hierarchy_fold_state.hpp"
#include "hierarchy_model.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QTreeView>

namespace vecto::ui::windows {
namespace {
std::string fold_key(const HierarchyRowKey* row) {
  if (!row) return {};
  switch (row->kind) {
  case HierarchyRowKind::artboard: return "artboard:" + std::string(row->id.text());
  case HierarchyRowKind::object: return "object:" + std::string(row->id.text());
  case HierarchyRowKind::style_tag: return "style:" + std::string(row->id.text());
  case HierarchyRowKind::audio_fx_tag: return "audio-fx:" + std::string(row->id.text());
  case HierarchyRowKind::appearance_effect:
    return "effect:" + std::string(row->style.text()) + ':' + std::string(row->id.text());
  default: return {};
  }
}
}  // namespace

HierarchyFoldState::HierarchyFoldState(QTreeView& tree, HierarchyModel& model, core::SessionCommands& session)
    : QObject(&tree), model_(model), session_(session) {
  const auto record = [this](const QModelIndex& row, bool collapsed) {
    if (!restoring_ && generation_ == session_.document_session_generation())
      session_.set_object_manager_row_collapsed(fold_key(model_.rowKey(row)), collapsed);
  };
  connect(&tree, &QTreeView::expanded, this, [record](const QModelIndex& row) { record(row, false); });
  connect(&tree, &QTreeView::collapsed, this, [record](const QModelIndex& row) { record(row, true); });
}

bool HierarchyFoldState::beginSync(QSet<QString>& collapsed_tags) {
  restoring_ = true;
  const auto generation = session_.document_session_generation();
  if (generation_ == generation) return false;
  generation_ = generation;
  collapsed_tags.clear();
  for (const auto& key : session_.object_manager_view_settings().collapsed_tags)
    collapsed_tags.insert(QString::fromStdString(key));
  saved_tags_ = collapsed_tags;
  return true;
}

void HierarchyFoldState::endSync() noexcept { restoring_ = false; }

bool HierarchyFoldState::initiallyExpanded(const QModelIndex& row) const {
  return model_.initiallyExpanded(row) &&
      !session_.object_manager_view_settings().collapsed_rows.contains(fold_key(model_.rowKey(row)));
}

void HierarchyFoldState::saveTags(const QSet<QString>& collapsed_tags) {
  if (restoring_ || generation_ != session_.document_session_generation() || collapsed_tags == saved_tags_) return;
  std::set<std::string> keys;
  for (const auto& key : collapsed_tags) keys.insert(key.toStdString());
  session_.set_object_manager_collapsed_tags(std::move(keys));
  saved_tags_ = collapsed_tags;
}
}  // namespace vecto::ui::windows
