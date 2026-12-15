#include "references_panel.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/image_intent.hpp"
#include "window_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "data_source_watcher.hpp"
#include "reference_tree.hpp"
#include "file_browser_dialog.hpp"
#include "font_family_popup.hpp"
#include "../field_menu_command.hpp"
#include <QtGui/QClipboard>
#include <QtGui/QDesktopServices>
#include <QtGui/QFontDatabase>
#include <QtCore/QUrl>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include "product_dialog.hpp"
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <algorithm>

namespace vecto::ui::windows {
void ReferencesPanel::menu(const QPoint& point) {
  QMenu menu(this);
  folder_menu(menu);
  const auto uses = selected_uses(); const auto sources = selected_sources();
  const bool files = std::ranges::any_of(sources, [](const auto& row) { return !row.locator.empty(); });
  const bool fonts = std::ranges::any_of(uses, [](const auto& use) { return use.kind == core::ReferenceKind::font; });
  const bool ready = !pending_ && (task_ == Task::idle || task_ == Task::scan);
  auto add = [&](const QString& name, bool enabled, std::function<void()> command) {
    auto* action = menu.addAction(name); action->setEnabled(enabled && ready);
    connect(action, &QAction::triggered, this, [this, command = std::move(command)] { ui::run_field_menu_command(this, this, command); });
    return action;
  };
  add("Relink…", !uses.empty(), [this] { browse(); });
  if(uses.size()==1)if(const auto* image=editor_.session.document().raster.find_image(uses.front().owner);image && image->gltf) {
    add("Restore Imported Assignments",true,[this,id=image->id] {
      const auto result=editor_.materials.restore_imported(id);
      if(!result.ok)message(QString::fromStdString(result.message));else if(changed_)changed_();
    });
    menu.actions().back()->setToolTip(attribute_tooltip("surface_material.restore_imported"));
    menu.setToolTipsVisible(true);
  }
  // Data Sources reload from their file or their address (URL sources have no file).
  add("Reload selected", files || !selected_data_sources().empty(), [this] { reload(false); });
  data_menu(menu, [&](const QString& name, const char* help, bool enabled, std::function<void()> command) {
    auto* action = add(name, enabled, std::move(command));
    action->setObjectName(QString::fromUtf8(help));
    action->setToolTip(attribute_action_tooltip(QString::fromUtf8(help)));
    menu.setToolTipsVisible(true);
    return action;
  });
  add("Reload changed sources", !rows_.empty(), [this] { reload(true); });
  menu.addSeparator();
  add("Make relative", files, [this] { path_mode(true); });
  add("Make absolute", files, [this] { path_mode(false); });
  add("Remap folder prefix…", !rows_.empty(), [this] { remap(); });
  add("Find missing in folder…", !rows_.empty(), [this] { find_missing(); });
  add("Collect project assets…", !rows_.empty(), [this] { collect(); });
  menu.addSeparator();
  add("Replace font…", fonts, [this] { replace_font(); });
  menu.addSeparator();
  add("Select users", !uses.empty(), [this] { show_users(false); });
  add("Show users in Object Manager", !uses.empty(), [this] { show_users(true); });
  add("Reveal in file manager", files, [this] { reveal_file(); });
  add("Copy stored paths", files, [this] { copy_path(false); });
  add("Copy resolved paths", files, [this] { copy_path(true); });
  menu.exec(point);
}
void ReferencesPanel::prepare(std::vector<core::ReferencePathEdit> edits, QString label) {
  if (edits.empty()) { message("Select source rows or individual usage rows first."); return; }
  if (!prepare_data(edits, label) || edits.empty()) return;
  start(Task::relink, [document = editor_.session.document(), edits = std::move(edits)](auto stop) { return prepare_references(document, edits, true, stop); }, std::move(label));
}
void ReferencesPanel::relink_uses(std::vector<core::ReferenceUse> uses, const QString& path) {
  if (relink_data_url(uses, path)) return;
  QString error; bool relative{};
  const auto locator = ReferencePathField::resolve(path, editor_.references.document_path(), error, relative);
  if (locator.empty()) { path_->error(error); message(error); return; }
  std::vector<core::ReferencePathEdit> edits;
  for (auto& use : uses) edits.push_back({std::move(use), locator, relative});
  prepare(std::move(edits), "Relink references");
}
void ReferencesPanel::browse() {
  const auto uses = selected_uses(); if (uses.empty()) return;
  const bool sequence = std::ranges::all_of(uses, [](const auto& use) { return use.kind == core::ReferenceKind::sequence; });
  const auto sources = selected_sources();
  const auto file = run_file_browser(this, {.mode = sequence ? FileBrowserMode::folder : FileBrowserMode::open,
      .title = sequence ? "Relink image sequence folder" : "Relink selected references",
      .filters = "All files (*)", .current_path = sources.empty() ? QString{} : QString::fromStdString(sources.front().locator)});
  if (file.isEmpty()) return;
  std::vector<core::ReferencePathEdit> edits;
  for (const auto& use : uses) {
    auto path = core::reference_path_edit(editor_.session.document(), use); path.locator = file.toUtf8().toStdString();
    edits.push_back(std::move(path));
  }
  prepare(std::move(edits), "Relink references");
}
void ReferencesPanel::reload(bool changed_only) {
  std::vector<core::ReferencePathEdit> edits;
  // Data Sources reload on the watcher's worker (7): not undo steps.
  std::vector<core::Uuid> data;
  if (changed_only) {
    for (const auto& row : rows_) {
      const auto found = health_.find(row.key);
      if (found == health_.end() || found->second.state != ReferenceState::changed) continue;
      for (const auto& use : row.uses) {
        if (use.kind == core::ReferenceKind::data) data.push_back(use.owner);
        else edits.push_back(core::reference_path_edit(editor_.session.document(), use));
      }
    }
  } else for (const auto& use : selected_uses()) {
    if (use.kind == core::ReferenceKind::data) { data.push_back(use.owner); continue; }
    auto path = core::reference_path_edit(editor_.session.document(), use);
    if (!path.locator.empty()) edits.push_back(std::move(path));
  }
  if (!data.empty()) data_watcher_->reload(data);
  if (edits.empty() && !data.empty()) { message("Reloading data…"); return; }
  if (edits.empty()) { message(changed_only ? "No changed sources to reload." : "Select a file-backed source to reload."); return; }
  prepare(std::move(edits), changed_only ? "Reload changed references" : "Reload references");
}
void ReferencesPanel::path_mode(bool relative) {
  if (relative && editor_.references.document_path().empty()) { message("Save the document before making paths relative."); return; }
  std::vector<core::ReferencePathEdit> edits;
  for (const auto& use : selected_uses()) if (const auto* row = reference(use); row && !row->locator.empty()) edits.push_back({use, row->locator, relative});
  const auto result = editor_.references.change_reference_paths(edits, relative ? "Make reference paths relative" : "Make reference paths absolute");
  if (!result.ok) { message(QString::fromStdString(result.message)); return; }
  changed_(); refresh(); message(relative ? "Paths are relative to the saved document folder." : "Paths are absolute.");
}
void ReferencesPanel::remap() {
  if (editor_.references.document_path().empty()) { message("Save the document before remapping relative folder paths."); }
  const auto selected = selected_uses();
  QDialog dialog(this); dialog.setWindowTitle("Remap reference folder"); dialog.setMinimumWidth(520);
  auto* layout = new QVBoxLayout(&dialog); auto* form = new QFormLayout;
  auto* from = new QLineEdit; auto* to = new QLineEdit;
  from->setPlaceholderText("Old folder prefix"); to->setPlaceholderText("New folder prefix");
  const auto sources = selected_sources();
  if (!sources.empty() && !sources.front().locator.empty()) from->setText(QString::fromStdString(core::reference_utf8_path(core::reference_file_path(sources.front().locator).parent_path())));
  form->addRow("From folder", from); form->addRow("To folder", to); layout->addLayout(form);
  auto* scope = new QComboBox; scope->addItems({"Whole document", "Current reference selection"}); scope->setCurrentIndex(selected.empty() ? 0 : 1); form->addRow("Scope", scope);
  auto* choose = new QToolButton; choose->setText("Choose destination folder…"); layout->addWidget(choose);
  connect(choose, &QToolButton::clicked, &dialog, [&] {
    const auto folder = run_file_browser(&dialog, {.mode = FileBrowserMode::folder, .title = "Remap destination", .current_path = to->text()});
    if (!folder.isEmpty()) to->setText(folder);
  });
  auto* explanation = new QLabel("Matching folder components are replaced; every affected source is prepared before one undoable change."); explanation->setWordWrap(true); layout->addWidget(explanation);
  auto* error_label = new QLabel; error_label->setWordWrap(true); layout->addWidget(error_label);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); layout->addWidget(buttons);
  std::vector<core::ReferencePathEdit> edits;
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
    QString error; bool ignored{};
    const auto old_path = ReferencePathField::resolve(from->text(), editor_.references.document_path(), error, ignored);
    const auto new_path = ReferencePathField::resolve(to->text(), editor_.references.document_path(), error, ignored);
    if (old_path.empty() || new_path.empty()) { error_label->setText(error); return; }
    const auto old_folder = core::reference_file_path(old_path), new_folder = core::reference_file_path(new_path);
    edits.clear();
    for (const auto& row : rows_) if (!row.locator.empty()) {
      const auto suffix = core::reference_file_path(row.locator).lexically_relative(old_folder);
      if (suffix.empty() || *suffix.begin() == "..") continue;
      for (const auto& use : row.uses) {
        if (scope->currentIndex() == 1 && std::ranges::find(selected, use) == selected.end()) continue;
        auto path = core::reference_path_edit(editor_.session.document(), use);
        path.locator = core::reference_utf8_path((new_folder / suffix).lexically_normal()); edits.push_back(std::move(path));
      }
    }
    if (edits.empty()) { error_label->setText("No references match this folder and scope."); return; }
    dialog.accept();
  });
  install_title_bar(dialog, {}, true);
  if (dialog.exec() == QDialog::Accepted) prepare(std::move(edits), "Remap reference folder");
}
void ReferencesPanel::find_missing() {
  std::vector<core::ExternalReference> missing;
  const auto selected = selected_sources(); const auto& candidates = selected.empty() ? rows_ : selected;
  for (const auto& row : candidates) {
    const auto found = health_.find(row.key);
    if (!row.locator.empty() && found != health_.end() && (found->second.state == ReferenceState::missing || found->second.state == ReferenceState::error)) missing.push_back(row);
  }
  if (missing.empty()) { message("No missing file references in this selection. Clear the selection to search the whole document."); return; }
  const auto folder = run_file_browser(this, {.mode = FileBrowserMode::folder, .title = "Find missing references recursively"});
  if (folder.isEmpty()) return;
  find_scope_ = selected_uses();
  start(Task::find, [document = editor_.session.document(), rows = std::move(missing), folder = core::reference_file_path(folder.toUtf8().toStdString())](auto stop) {
    return find_references(document, rows, folder, stop);
  }, "Finding missing references");
}
void ReferencesPanel::choose_matches(std::vector<ReferenceMatch> matches) {
  std::vector<core::ReferencePathEdit> edits; std::size_t unresolved{};
  const auto session = editor_.session.document_session_generation(), revision = editor_.session.document().mutation_revision();
  const auto scope = std::move(find_scope_);
  for (const auto& match : matches) {
    if (match.candidates.empty()) { ++unresolved; continue; }
    QString chosen;
    if (match.exact && match.candidates.size() == 1) chosen = QString::fromStdString(match.candidates.front());
    else {
      QStringList options{"Skip this source"}; for (const auto& path : match.candidates) options.push_back(QString::fromStdString(path));
      const auto picked = prompt_choice(this, "Choose replacement for " + QString::fromStdString(match.reference.name),
          match.exact ? "Multiple content matches — choose a target:" : "No content match. Choose a same-name file to accept its contents:", options, 0, "Relink");
      if (!picked) { message("Find Missing cancelled; no links changed."); return; }
      chosen = *picked;
      if (chosen == options.front()) { ++unresolved; continue; }
    }
    for (const auto& use : match.reference.uses) {
      if (!scope.empty() && std::ranges::find(scope, use) == scope.end()) continue;
      auto path = core::reference_path_edit(editor_.session.document(), use); path.locator = chosen.toUtf8().toStdString();
      edits.push_back(std::move(path));
    }
  }
  if (session != editor_.session.document_session_generation() || revision != editor_.session.document().mutation_revision()) { message("Document changed while choosing replacements. Retry Find Missing."); return; }
  if (edits.empty()) { message(QString("No links changed. %1 sources remain unresolved.").arg(unresolved)); return; }
  prepare(std::move(edits), QString("Relink found references (%1 unresolved)").arg(unresolved));
}
void ReferencesPanel::collect() {
  if (editor_.references.document_path().empty()) { message("Save the document before collecting its assets."); return; }
  const auto folder = run_file_browser(this, {.mode = FileBrowserMode::folder, .title = "Collect project assets into folder",
      .current_path = QString::fromStdString(core::reference_utf8_path(editor_.references.document_path().parent_path()))});
  if (folder.isEmpty()) return;
  // Data Sources collect the data last loaded, which a save would store (3.3).
  auto document = editor_.session.document();
  editor_.data_sources.store().adopt_into(document);
  start(Task::collect, [document = std::move(document), resources = fonts(), folder = core::reference_file_path(folder.toUtf8().toStdString())](auto stop) {
    return collect_references(document, folder, resources, stop);
  }, "Collect project assets");
}
void ReferencesPanel::replace_font() {
  auto uses = selected_uses(); std::erase_if(uses, [](const auto& use) { return use.kind != core::ReferenceKind::font; });
  if (uses.empty()) return;
  auto* popup = new FontFamilyPopup(this); popup->setAttribute(Qt::WA_DeleteOnClose);
  const auto session = editor_.session.document_session_generation(), revision = editor_.session.document().mutation_revision();
  popup->commit = [this, uses, session, revision](const QString& family) {
    if (session != editor_.session.document_session_generation() || revision != editor_.session.document().mutation_revision()) { message("Document changed while choosing a font. Retry Replace Font."); return false; }
    const auto result = editor_.references.replace_reference_font(uses, family.toUtf8().toStdString());
    if (!result.ok) { message(QString::fromStdString(result.message)); return false; }
    changed_(); refresh(); return true;
  };
  QSet<QString> used; for (const auto& row : rows_) if (row.kind == core::ReferenceKind::font) for (const auto& use : row.uses) used.insert(QString::fromStdString(use.slot));
  popup->open(*actions_, QFontDatabase::families(), used, QString::fromStdString(uses.front().slot));
}
void ReferencesPanel::show_users(bool reveal) {
  std::vector<core::Uuid> owners;
  for (const auto& use : selected_uses()) {
    // A Data Source owns itself; its users are the objects reading it.
    const auto users = use.kind == core::ReferenceKind::data ? editor_.data_sources.used_by(use.owner) : std::vector{use.owner};
    for (const auto& owner : users) if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
  }
  if (owners.empty()) return;
  const auto result = editor_.session.set_selection(owners, owners.front());
  if (!result.ok) { message(QString::fromStdString(result.message)); return; }
  changed_(); if (reveal) reveal_();
}
void ReferencesPanel::copy_path(bool resolved) {
  QStringList paths;
  for (const auto& use : selected_uses()) {
    const auto path = core::reference_path_edit(editor_.session.document(), use);
    if (!path.locator.empty()) paths.push_back(QString::fromStdString(resolved ? path.locator : core::stored_reference_path(path.locator, path.relative_path, editor_.references.document_path())));
  }
  paths.removeDuplicates();
  QApplication::clipboard()->setText(paths.join('\n'));
}
void ReferencesPanel::reveal_file() {
  for (const auto& row : selected_sources()) if (!row.locator.empty()) {
    auto path = core::reference_file_path(row.locator); if (row.kind != core::ReferenceKind::sequence) path = path.parent_path();
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(core::reference_utf8_path(path)))); return;
  }
}
} // namespace vecto::ui::windows
