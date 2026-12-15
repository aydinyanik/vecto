// Data Sources in the References panel (docs/features/data-sources.md 5, 7): the source rows'
// status, their "Used by" rows, Add Data File, Remove, the Reload mode and the preview popup.
#include "references_panel.hpp"

#include "attribute_tooltips.hpp"
#include "data_source_panel.hpp"
#include "data_source_url.hpp"
#include "data_source_ui.hpp"
#include "data_source_watcher.hpp"
#include "file_browser_dialog.hpp"
#include "reference_preview.hpp"
#include "reference_tree.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "../field_menu_command.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/data_url.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QFileInfo>
#include <QtCore/QSignalBlocker>
#include <QtGui/QPainter>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QTreeWidgetItemIterator>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

constexpr int row_role = Qt::UserRole, use_role = Qt::UserRole + 1, key_role = Qt::UserRole + 2;
constexpr int status_color_role = Qt::UserRole + 9;

QString object_name(const core::Document& document, const core::Uuid& id) {
  const auto name = document.name_of(id);
  return name.empty() ? QStringLiteral("Unnamed object") : QString::fromUtf8(name.data(), qsizetype(name.size()));
}

QPixmap status_dot(const QColor& color, qreal ratio) {
  const int side = 10;
  QPixmap pixmap(QSize(side, side) * ratio);
  pixmap.setDevicePixelRatio(ratio);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  painter.drawEllipse(QRectF(1.5, 1.5, side - 3, side - 3));
  return pixmap;
}

std::string data_row_key(const core::Uuid& source) {
  return std::to_string(static_cast<int>(core::ReferenceKind::data)) + '\n' + source.text();
}

}  // namespace

std::vector<core::Uuid> ReferencesPanel::selected_data_sources() const {
  std::vector<core::Uuid> result;
  for (auto* item : tree_->selectedItems()) {
    // A source row, its own row, its "Used by" row or one of its readers.
    auto* cursor = item;
    while (cursor && !cursor->data(0, row_role).isValid()) cursor = cursor->parent();
    if (!cursor) continue;
    const auto row = static_cast<std::size_t>(cursor->data(0, row_role).toInt());
    if (row >= rows_.size() || rows_[row].kind != core::ReferenceKind::data || rows_[row].uses.empty()) continue;
    const auto id = rows_[row].uses.front().owner;
    if (std::ranges::find(result, id) == result.end()) result.push_back(id);
  }
  return result;
}

bool ReferencesPanel::data_changed_on_disk(const core::Uuid& source) const {
  const auto found = health_.find(data_row_key(source));
  return found != health_.end() && found->second.state == ReferenceState::changed;
}

QPixmap ReferencesPanel::data_thumbnail(int) const {
  const auto color = theme_color(QColor("#AAB4C2"), tree_).name().toLatin1();
  return ui_icon_pixmap(u"sheet", {24, 24}, color, devicePixelRatioF());
}

bool ReferencesPanel::prepare_data(std::vector<core::ReferencePathEdit>& edits, const QString& label) {
  std::vector<core::ReferencePathEdit> data;
  std::erase_if(edits, [&](const core::ReferencePathEdit& edit) {
    if (edit.use.kind != core::ReferenceKind::data) return false;
    data.push_back(edit);
    return true;
  });
  if (data.empty()) return true;
  // The record's location changes in one undo step; the data then reloads (not an undo step).
  const auto result = editor_.references.change_reference_paths(data, label.toUtf8().toStdString());
  if (!result.ok) {
    message(QString::fromStdString(result.message));
    path_->error(QString::fromStdString(result.message));
    return false;
  }
  std::vector<core::Uuid> sources;
  for (const auto& edit : data) sources.push_back(edit.use.owner);
  data_watcher_->reload(sources);
  health_.clear();
  force_rebuild_ = true;
  if (changed_) changed_();
  message(edits.empty() ? QStringLiteral("Relinked. Reloading data…") : label + QStringLiteral("…"));
  return true;
}

void ReferencesPanel::add_data_readers(QTreeWidgetItem* item, const core::ExternalReference& row) {
  if (row.uses.empty()) return;
  update_missing_images(item, row);
  const auto readers = editor_.data_sources.used_by(row.uses.front().owner);
  item->setText(2, QString::number(readers.size()));
  item->setToolTip(2, attribute_tooltip(QStringLiteral("data.used_by")));
  if (readers.empty()) return;
  auto* group = new QTreeWidgetItem(item, {QStringLiteral("Used by (%1)").arg(readers.size())});
  group->setData(0, key_role, QString::fromStdString(row.key) + QStringLiteral("\nused-by"));
  group->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
  group->setToolTip(0, attribute_tooltip(QStringLiteral("data.used_by")));
  const auto& document = editor_.session.document();
  for (const auto& reader : readers) {
    auto* child = new QTreeWidgetItem(group, {object_name(document, reader)});
    child->setData(0, kReferenceReaderRole, QString::fromStdString(reader.text()));
    child->setData(0, key_role, QString::fromStdString(row.key + '\n' + "reader\n" + reader.text()));
    child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    child->setToolTip(0, attribute_tooltip(QStringLiteral("data.used_by")));
  }
  group->setExpanded(true);
}

void ReferencesPanel::update_missing_images(QTreeWidgetItem* item, const core::ExternalReference& row) {
  const auto key = QString::fromStdString(row.key) + QStringLiteral("\nmissing-files");
  QTreeWidgetItem* group{};
  for (int i = 0; i < item->childCount() && !group; ++i)
    if (item->child(i)->data(0, key_role).toString() == key) group = item->child(i);
  const auto missing = editor_.data_sources.store().unavailable_images(row.uses.front().owner);
  QStringList files, reasons;
  for (const auto& image : missing) {
    files.push_back(QString::fromStdString(image->file));
    reasons.push_back(QString::fromStdString(image->message));
  }
  if (group && group->data(1, key_role).toStringList() == files + reasons) return;
  const bool expanded = !group || group->isExpanded();
  delete group;
  if (files.isEmpty()) return;
  group = new QTreeWidgetItem({QStringLiteral("Missing files (%1)").arg(files.size())});
  item->insertChild(0, group);
  group->setData(0, key_role, key);
  group->setData(1, key_role, files + reasons);
  group->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
  group->setToolTip(0, attribute_tooltip(QStringLiteral("data.missing_files")));
  for (qsizetype i = 0; i < files.size(); ++i) {
    auto* child = new QTreeWidgetItem(group, {QFileInfo(files[i]).fileName()});
    child->setData(0, key_role, key + QLatin1Char('\n') + files[i]);
    child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    child->setToolTip(0, reasons[i]);
  }
  group->setExpanded(expanded);
}

void ReferencesPanel::select_reader(QTreeWidgetItem* item) {
  if (!item || !item->data(0, kReferenceReaderRole).isValid()) return;
  const core::Uuid reader{item->data(0, kReferenceReaderRole).toString().toStdString()};
  const auto result = editor_.session.set_selection({reader}, reader);
  if (!result.ok) {
    message(QString::fromStdString(result.message));
    return;
  }
  if (changed_) changed_();
}

void ReferencesPanel::update_data_rows() {
  // The data last loaded is what a save stores (3.3): checks compare the file with it.
  bool rescan{};
  for (auto& row : rows_) {
    if (row.kind != core::ReferenceKind::data || row.uses.empty()) continue;
    const auto* entry = editor_.data_sources.entry(row.uses.front().owner);
    const auto digest = entry ? std::string(entry->bytes.digest()) : std::string{};
    if (digest.empty() || digest == row.digest) continue;
    row.digest = digest;
    health_.erase(row.key);
    if (task_ == Task::scan) outdated_health_.insert(row.key);
    rescan = true;
  }
  if (rescan) scan_after_ = 0;
  const QSignalBlocker blocker(tree_);
  for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
    auto* item = *it;
    if (!item->data(0, row_role).isValid() || item->data(0, use_role).toInt() != -1) continue;
    const auto index = static_cast<std::size_t>(item->data(0, row_role).toInt());
    if (index >= rows_.size() || rows_[index].kind != core::ReferenceKind::data || rows_[index].uses.empty()) continue;
    const auto source = rows_[index].uses.front().owner;
    const auto* entry = editor_.data_sources.entry(source);
    update_missing_images(item, rows_[index]);
    const auto health = health_.find(rows_[index].key);
    const bool missing = health != health_.end() && health->second.state == ReferenceState::missing;
    const bool held = editor_.data_sources.store().held(source);
    const bool waiting = editor_.data_sources.store().waiting(source);
    // Data that waits on Hold was read: the file only looks changed against what is shown.
    const bool changed = !waiting && data_changed_on_disk(source);
    auto status = data_source_status(entry);
    if (waiting) status = QStringLiteral("New data waiting");
    else if (missing) status = QStringLiteral("Missing");
    else if (changed) status = QStringLiteral("File changed — Reload");
    else if (held) status = QStringLiteral("Hold");
    auto tooltip = data_source_status_line(entry);
    if (missing) tooltip = QString::fromStdString(health->second.message) + QStringLiteral("\nShowing the data saved with the document.");
    else if (changed) tooltip = attribute_tooltip(QStringLiteral("data.file_changed"));
    tooltip += QStringLiteral("\n") + data_source_load_time(entry);
    if (waiting || held) tooltip = attribute_tooltip(QStringLiteral("data.hold")) + QStringLiteral("\n") + tooltip;
    if (const auto* record = editor_.session.document().data.find(source)) {
      if (record->url.empty() && record->locator.empty() && item->text(3) != QStringLiteral("Pushed"))
        item->setText(3, QStringLiteral("Pushed"));
      if (!record->url.empty()) {
        tooltip += QStringLiteral("\n") + data_text(record->url);
        // A URL source has no file location: show the address, not the System mode of a font.
        const auto address = data_text(record->url);
        if (item->text(3) != QStringLiteral("Web")) item->setText(3, QStringLiteral("Web"));
        if (item->text(4) != address) {
          item->setText(4, address);
          item->setToolTip(4, address);
        }
      }
      if (const auto note = data_source_location_note(*record); !note.isEmpty()) tooltip += QStringLiteral("\n") + note;
    }
    auto color = data_source_status_color(entry, changed || held, tree_);
    if (missing && !waiting) color = theme_color(QColor("#E5604F"), tree_);
    if (item->text(1) != status) item->setText(1, status);
    if (item->toolTip(1) != tooltip) item->setToolTip(1, tooltip);
    if (item->data(1, status_color_role).toString() != color.name()) {
      item->setData(1, status_color_role, color.name());
      item->setIcon(1, QIcon(status_dot(color, devicePixelRatioF())));
    }
  }
  if (data_panel_ && data_panel_->isVisible()) data_panel_->refresh();
}

void ReferencesPanel::open_data_preview(std::size_t row, QPoint position) {
  if (row >= rows_.size() || rows_[row].uses.empty()) return;
  if (!preview_) preview_ = new ReferencePreview(this);
  if (!data_panel_) {
    data_panel_ = new DataSourcePanel(editor_, [this] {
      if (changed_) changed_();
    }, preview_);
    data_panel_->reload = [this](const core::Uuid& source) { data_watcher_->reload({source}); };
    data_panel_->file_changed = [this](const core::Uuid& source) { return data_changed_on_disk(source); };
  }
  data_panel_->setSource(rows_[row].uses.front().owner);
  preview_->openWidget(data_panel_, QString::fromStdString(rows_[row].name), position, {620, 460});
}

void ReferencesPanel::add_data_file() {
  const auto folder = editor_.references.document_path().empty()
      ? QString{}
      : QString::fromStdString(core::reference_utf8_path(editor_.references.document_path().parent_path()));
  const auto file = run_file_browser(this, {.mode = FileBrowserMode::open, .title = QStringLiteral("Add data file"),
                                            .filters = QStringLiteral("Data files (*.csv *.tsv *.json *.txt);;All files (*)"),
                                            .current_path = folder});
  if (file.isEmpty()) return;
  message(QStringLiteral("Reading %1…").arg(file));
  data_watcher_->add_file(file.toUtf8().toStdString(), [this](const core::ActionResult& result, const core::Uuid& id) {
    if (!result.ok) {
      message(QString::fromStdString(result.message));
      return;
    }
    const auto* record = editor_.session.document().data.find(id);
    message(record ? QStringLiteral("Added %1: %2.").arg(data_source_name(*record), data_source_size(editor_.data_sources.entry(id)))
                   : QStringLiteral("Added the data file."));
    force_rebuild_ = true;
    if (changed_) changed_();
  });
}

void ReferencesPanel::paste_data_url() {
  const auto text = prompt_data_url(this, QStringLiteral("Add Data URL"));
  if (!text) return;
  message(QStringLiteral("Reading the address…"));
  add_data_url(this, editor_, *text, [this](const core::ActionResult& result, const core::Uuid& id) {
    if (!result.ok) {
      message(QString::fromStdString(result.message));
      return;
    }
    const auto* record = editor_.session.document().data.find(id);
    message(record ? QStringLiteral("Added %1: %2.").arg(data_source_name(*record), data_source_size(editor_.data_sources.entry(id)))
                   : QStringLiteral("Added the address."));
    force_rebuild_ = true;
    if (changed_) changed_();
  });
}

void ReferencesPanel::collect_data_csv() {
  const auto sources = selected_data_sources();
  const auto& document = editor_.session.document();
  const auto found = std::ranges::find_if(sources, [&](const core::Uuid& id) {
    const auto* record = document.data.find(id);
    return record && !record->url.empty();
  });
  if (found == sources.end()) {
    message(QStringLiteral("Select a URL Data Source to collect."));
    return;
  }
  const auto id = *found;
  const auto* record = document.data.find(id);
  const bool tsv = record->format == core::DataFormat::tsv;
  const bool json = record->format == core::DataFormat::json;
  const auto extension = json ? QStringLiteral(".json") : tsv ? QStringLiteral(".tsv") : QStringLiteral(".csv");
  const auto folder = editor_.references.document_path().empty()
      ? QString{}
      : QString::fromStdString(core::reference_utf8_path(editor_.references.document_path().parent_path()));
  const auto file = run_file_browser(this, {.mode = FileBrowserMode::save, .title = json ? QStringLiteral("Collect to JSON") : QStringLiteral("Collect to CSV"),
                                            .filters = json  ? QStringLiteral("JSON files (*.json);;All files (*)")
                                                       : tsv ? QStringLiteral("TSV files (*.tsv);;All files (*)")
                                                             : QStringLiteral("CSV files (*.csv);;All files (*)"),
                                            .current_path = folder,
                                            .suggested_name = data_source_name(*record) + extension});
  if (file.isEmpty()) return;
  const auto name = data_source_name(*record);
  const auto result = editor_.data_sources.collect(id, file.toUtf8().toStdString());
  if (!result.ok) {
    message(QString::fromStdString(result.message));
    return;
  }
  health_.clear();
  force_rebuild_ = true;
  if (changed_) changed_();
  message(QStringLiteral("Saved %1 as %2 and linked the source to the file.").arg(name, file));
}

bool ReferencesPanel::relink_data_url(const std::vector<core::ReferenceUse>& uses, const QString& path) {
  const auto text = path.trimmed();
  if (!text.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive) &&
      !text.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive))
    return false;
  std::vector<core::Uuid> sources;
  for (const auto& use : uses) {
    if (use.kind != core::ReferenceKind::data) {
      message(QStringLiteral("Only Data Sources can be linked to a web address."));
      return true;
    }
    if (std::ranges::find(sources, use.owner) == sources.end()) sources.push_back(use.owner);
  }
  std::string error;
  const auto url = core::normalize_data_url(text.toStdString(), &error);
  if (url.empty() || sources.empty()) {
    const auto reason = url.empty() ? QString::fromStdString(error) : QStringLiteral("Select a Data Source to relink.");
    path_->error(reason);
    message(reason);
    return true;
  }
  for (const auto& id : sources) {
    core::DataSourceEdit change;
    change.url = url;
    const auto result = editor_.data_sources.edit(id, change);
    if (!result.ok && result.message != "Data Source edit made no change") {
      message(QString::fromStdString(result.message));
      return true;
    }
  }
  // The record changed in one undo step per source; the data now loads from the address.
  data_watcher_->reload(sources);
  health_.clear();
  force_rebuild_ = true;
  if (changed_) changed_();
  message(QStringLiteral("Relinked to the address. Loading…"));
  return true;
}

void ReferencesPanel::remove_data_sources() {
  const auto sources = selected_data_sources();
  if (sources.empty()) {
    message(QStringLiteral("Select a Data Source to remove."));
    return;
  }
  QStringList reports;
  for (const auto& id : sources) {
    const auto* record = editor_.session.document().data.find(id);
    if (!record) continue;
    const auto name = data_source_name(*record);
    std::vector<core::Uuid> readers;
    const auto result = editor_.data_sources.remove(id, &readers);
    if (!result.ok) {
      reports.push_back(QString::fromStdString(result.message));
      continue;
    }
    if (readers.empty()) {
      reports.push_back(QStringLiteral("Removed %1.").arg(name));
      continue;
    }
    QStringList names;
    for (const auto& reader : readers) names.push_back(object_name(editor_.session.document(), reader));
    reports.push_back(QStringLiteral("Removed %1. Still read by %2 (%3); they keep their own values until you undo or "
                                     "link them again.")
                          .arg(name)
                          .arg(readers.size() == 1 ? QStringLiteral("1 object") : QStringLiteral("%1 objects").arg(readers.size()))
                          .arg(names.join(QStringLiteral(", "))));
  }
  force_rebuild_ = true;
  if (changed_) changed_();
  refresh();
  message(reports.join(QLatin1Char(' ')));
}

void ReferencesPanel::data_menu(QMenu& menu,
    const std::function<QAction*(const QString&, const char*, bool, std::function<void()>)>& add) {
  const auto sources = selected_data_sources();
  menu.addSeparator();
  add(QStringLiteral("Add Data File…"), "data.add_file", true, [this] { add_data_file(); });
  add(QStringLiteral("Add Data URL…"), "data.add_url", true, [this] { paste_data_url(); });
  add(QStringLiteral("Remove Data Source"), "data.remove", !sources.empty(), [this] { remove_data_sources(); });
  if (sources.empty()) return;
  const auto& document = editor_.session.document();
  const bool url = std::ranges::any_of(sources, [&](const core::Uuid& id) {
    const auto* record = document.data.find(id);
    return record && !record->url.empty();
  });
  const bool json = std::ranges::any_of(sources, [&](const core::Uuid& id) {
    const auto* record = document.data.find(id);
    return record && !record->url.empty() && record->format == core::DataFormat::json;
  });
  add(json ? QStringLiteral("Collect to JSON…") : QStringLiteral("Collect to CSV…"), "data.collect_csv", url, [this] { collect_data_csv(); });
  const auto all = [&](core::DataReloadMode mode) {
    return std::ranges::all_of(sources, [&](const core::Uuid& id) {
      const auto* record = document.data.find(id);
      return record && record->reload == mode;
    });
  };
  auto* modes = menu.addMenu(QStringLiteral("Reload Mode"));
  modes->setObjectName(QStringLiteral("data.reload_mode"));
  modes->setToolTipsVisible(true);
  modes->menuAction()->setToolTip(attribute_action_tooltip(QStringLiteral("data.option.reload_mode")));
  for (const auto& [mode, text] : {std::pair{core::DataReloadMode::manual, QStringLiteral("Manual")},
                                   std::pair{core::DataReloadMode::always_on, QStringLiteral("Always On")}}) {
    auto* action = modes->addAction(text);
    action->setCheckable(true);
    action->setChecked(all(mode));
    action->setToolTip(attribute_action_tooltip(QStringLiteral("data.option.reload_mode")));
    connect(action, &QAction::triggered, this, [this, sources, mode] {
      ui::run_field_menu_command(this, this, [this, sources, mode] {
        for (const auto& id : sources) {
          core::DataSourceEdit change;
          change.reload = mode;
          const auto result = editor_.data_sources.edit(id, change);
          if (!result.ok && result.message != "Data Source edit made no change") message(QString::fromStdString(result.message));
        }
        if (changed_) changed_();
      });
    });
  }
}

}  // namespace vecto::ui::windows
