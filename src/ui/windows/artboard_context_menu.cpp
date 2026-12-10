#include "artboard_context_menu.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/artboard_commands.hpp"

namespace vecto::ui::windows {

ArtboardContextMenu::ArtboardContextMenu(core::EditorServices& editor, std::function<void()> changed,
                    std::function<void(QString)> failed, QWidget* parent)
  : editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)), parent_(parent) {}

void ArtboardContextMenu::show(const core::Uuid& id, QPoint global_position) {
  const auto* board = editor_.session.document().find_artboard(id);
  if (!board) return;
  (void)editor_.artboards.activate_artboard(id);
  QMenu menu(parent_);
  auto* create = menu.addAction(ui_icon(u"file-plus"), QStringLiteral("New Artboard"));
  auto* copy = menu.addAction(ui_icon(u"copy"), QStringLiteral("Copy Artboard"));
  auto* paste = menu.addAction(ui_icon(u"clipboard-paste"), QStringLiteral("Paste Artboard"));
  paste->setEnabled(copied_.has_value());
  auto* duplicate = menu.addAction(ui_icon(u"copy-plus"), QStringLiteral("Duplicate Artboard"));
  menu.addSeparator();
  auto* rename = menu.addAction(ui_icon(u"pencil"), QStringLiteral("Rename Artboard…"));
  auto* remove = menu.addAction(ui_icon(u"trash-2"), QStringLiteral("Delete Artboard"));
  remove->setEnabled(editor_.session.document().artboards().size() > 1);
  if (auto* render = parent_->window()->findChild<QAction*>(QStringLiteral("RenderSettings"))) {
    menu.addSeparator();
    menu.addAction(render); // Same command/settings as File, Render and search.
  }

  const auto* chosen = menu.exec(global_position);
  if (chosen == create) apply(editor_.artboards.create_artboard());
  else if (chosen == copy) copied_ = snapshot(*board);
  else if (chosen == paste && copied_) paste_snapshot(*copied_);
  else if (chosen == duplicate) paste_snapshot(snapshot(*board));
  else if (chosen == rename) rename_board(id, QString::fromStdString(board->name));
  else if (chosen == remove) apply(editor_.artboards.delete_artboard(id));
}

auto ArtboardContextMenu::snapshot(const core::ArtboardIntent& board) -> Snapshot {
  return {board.id};
}

void ArtboardContextMenu::paste_snapshot(const Snapshot& source) {
  apply(editor_.artboards.duplicate_artboard(source.source));
}

void ArtboardContextMenu::rename_board(const core::Uuid& id, const QString& current) {
  const QString name = prompt_text(parent_, QStringLiteral("Rename Artboard"), QStringLiteral("Name"), current,
                                   QStringLiteral("Rename")).value_or(QString{}).trimmed();
  if (!name.isEmpty() && name != current) apply(editor_.artboards.rename_artboard(id, name.toStdString()));
}

void ArtboardContextMenu::apply(const core::ActionResult& result) {
  if (!result.ok) { fail(result); return; }
  changed_();
}

void ArtboardContextMenu::fail(const core::ActionResult& result) {
  failed_(QString::fromStdString(result.message));
}

}  // namespace vecto::ui::windows
