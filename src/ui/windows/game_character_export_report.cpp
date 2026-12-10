// The report list of Export Game Character (GAME-004): one row per contribution, nested under the
// row of the nearest reported ancestor; the check box includes or excludes the row for this export.
// GAME-040 adds the Drift column, the status filter and Save Report…; GAME-013 the rows per
// Deformation mode and the fitting stage of a running export.
#include "game_character_export_window.hpp"

#include "file_browser_dialog.hpp"
#include "game_character_preview_page.hpp"  // GAME-041
#include "lottie_export_widgets.hpp"
#include "vecto/application/game_character_corrections.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtGui/QPainter>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <span>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QStyle>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTreeWidget>

namespace vecto::ui::windows {
namespace {
using application::GameCharacterStatus;

constexpr std::array kStatuses{GameCharacterStatus::live, GameCharacterStatus::converted, GameCharacterStatus::baked,
                               GameCharacterStatus::refused, GameCharacterStatus::not_in_output};

// Columns of the report list.
enum Column { kInclude, kObject, kWhat, kStatus, kDrift, kReason };
// Item data: a parent kept only to show where a filtered row sits (no check box, no status).
constexpr int kContextRole = Qt::UserRole + 1;
// Item data (Object column): the row is drawn in the disabled text colour.
constexpr int kDimmedRole = Qt::UserRole + 2;

// The application style sheet gives tree items one text colour, which overrides an item's own
// foreground. A dimmed row (excluded, or a filter's context line) draws everything but its text
// through the style, then its text in the palette's disabled text colour (the theme's Muted).
class DimmedRowDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    if (!index.sibling(index.row(), kObject).data(kDimmedRole).toBool()) {
      QStyledItemDelegate::paint(painter, option, index);
      return;
    }
    QStyleOptionViewItem item(option);
    initStyleOption(&item, index);
    const auto text = item.text;
    item.text.clear();
    const auto* widget = option.widget;
    auto* style = widget ? widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &item, painter, widget);
    if (text.isEmpty()) return;
    item.text = text;
    const auto area = style->subElementRect(QStyle::SE_ItemViewItemText, &item, widget).adjusted(4, 0, -4, 0);
    const auto muted = widget ? widget->palette().color(QPalette::Disabled, QPalette::WindowText)
                              : option.palette.color(QPalette::Disabled, QPalette::WindowText);
    painter->save();
    painter->setFont(item.font);
    painter->setPen(muted);
    painter->drawText(area, static_cast<int>(item.displayAlignment),
                      item.fontMetrics.elidedText(text, Qt::ElideRight, area.width()));
    painter->restore();
  }
};

// The Lottie report's theme-aware status colours: the same five meanings.
QColor status_color(GameCharacterStatus status) {
  switch (status) {
    case GameCharacterStatus::live: return lottie_ui::status_color(application::LottieStatus::native);
    case GameCharacterStatus::converted: return lottie_ui::status_color(application::LottieStatus::vector_conversion);
    case GameCharacterStatus::baked: return lottie_ui::status_color(application::LottieStatus::raster_fallback);
    case GameCharacterStatus::refused: return lottie_ui::status_color(application::LottieStatus::blocked);
    case GameCharacterStatus::not_in_output: return lottie_ui::status_color(application::LottieStatus::not_in_output);
  }
  return {};
}

QIcon status_dot(GameCharacterStatus status, qreal dpr) {
  QPixmap image(QSize(qRound(8 * dpr), qRound(8 * dpr)));
  image.setDevicePixelRatio(dpr);
  image.fill(Qt::transparent);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(status_color(status));
  painter.drawEllipse(QRectF(0, 0, 8, 8));
  return QIcon(image);
}

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

// GAME-040: a drift in document units (logical pixels): two decimals, or two significant
// digits below 0.01 ("0.40 px", "0.002 px", "0.0000033 px").
QString drift_text(double drift) {
  if (drift <= 0) return QStringLiteral("0 px");
  const int decimals = drift >= 0.01 ? 2 : std::min(8, 1 - static_cast<int>(std::floor(std::log10(drift))));
  return QString::number(drift, 'f', decimals) + QStringLiteral(" px");
}

// GAME-040: the report in the form the bridge preflight returns (`report`) and `vecto-cli
// --report` writes per character: the same fields for every row, filtered out or not.
QJsonObject report_json(const application::GameCharacterPlan& plan) {
  QJsonObject counts;
  for (const auto status : kStatuses)
    counts[text_of(application::game_character_status_name(status))] = static_cast<double>(plan.count(status));
  QJsonArray rows;
  for (const auto& row : plan.rows)
    rows.append(QJsonObject{{"id", text_of(row.id)},
                            {"object", text_of(row.source.text())},
                            {"name", text_of(row.name)},
                            {"feature", text_of(row.feature)},
                            {"status", text_of(application::game_character_status_name(row.status))},
                            {"reason", text_of(row.reason)},
                            {"excluded", row.excluded},
                            {"drift", row.drift ? QJsonValue(*row.drift) : QJsonValue(QJsonValue::Null)},
                            {"drift_action", row.drift_action.empty() ? QJsonValue(QJsonValue::Null)
                                                                      : QJsonValue(text_of(row.drift_action))},
                            {"drift_frame", row.drift_frame ? QJsonValue(*row.drift_frame) : QJsonValue(QJsonValue::Null)}});
  const QJsonObject settings{{"output_name", text_of(plan.settings.output_name)},
                             {"atlas_scale", plan.settings.atlas_scale},
                             {"padding", static_cast<double>(plan.settings.padding)},
                             {"deformation", text_of(core::game_character_deformation_name(plan.settings.deformation))},
                             {"tolerance", plan.settings.tolerance}};
  return {{"name", text_of(plan.name)},
          {"settings", settings},
          {"exportable", plan.exportable()},
          {"counts", counts},
          {"rows", rows},
          {"nodes", static_cast<double>(plan.nodes.size())},
          {"cutouts", static_cast<double>(plan.parts.size())},
          {"actions", static_cast<double>(plan.actions.size())},
          {"keyable", false}};
}
}  // namespace

QString game_character_status_label(GameCharacterStatus status) {
  switch (status) {
    case GameCharacterStatus::live: return QStringLiteral("Live");
    case GameCharacterStatus::converted: return QStringLiteral("Converted");
    case GameCharacterStatus::baked: return QStringLiteral("Baked");
    case GameCharacterStatus::refused: return QStringLiteral("Refused");
    case GameCharacterStatus::not_in_output: return QStringLiteral("Not in output");
  }
  return {};
}

void GameCharacterExportWindow::refresh_status_marks() {
  // Status colours follow the active theme; a live theme change repaints them (changeEvent).
  for (std::size_t i = 0; i < kStatuses.size(); ++i) {
    const auto status = kStatuses[i];
    count_labels_[i]->setTextFormat(Qt::RichText);
    count_labels_[i]->setText(QStringLiteral("<span style=\"color:%1\">●</span>&nbsp;%2 %3")
                                  .arg(status_color(status).name())
                                  .arg(plan_.count(status))
                                  .arg(game_character_status_label(status)));
  }
  const auto dpr = devicePixelRatioF();
  // An excluded row keeps its status and reason in the shared disabled text colour; so do the
  // context lines of a filtered list (DimmedRowDelegate paints them).
  if (!dynamic_cast<DimmedRowDelegate*>(report_->itemDelegate()))
    report_->setItemDelegate(new DimmedRowDelegate(report_));
  for (auto& [id, item] : items_) {
    const bool context = item->data(kInclude, kContextRole).toBool();
    const bool dimmed = context || item->checkState(kInclude) == Qt::Unchecked;
    item->setData(kObject, kDimmedRole, dimmed);  // not column 0: its changes mean a tick
    if (context) continue;
    const auto status = static_cast<GameCharacterStatus>(item->data(kStatus, Qt::UserRole).toInt());
    item->setIcon(kStatus, status_dot(status, dpr));
  }
}

void GameCharacterExportWindow::fill_report() {
  filling_ = true;
  const auto selected = report_->currentItem() ? report_->currentItem()->data(0, Qt::UserRole).toString() : QString();
  report_->clear();
  items_.clear();
  const auto& document = editor_.session.document();
  // GAME-013/040: binding rows (Weighted and Mesh) and, under Deformation Both, the Corrections row
  // of each Mesh binding, which sits right under the binding's Live Mesh row.
  std::set<std::string> bindings;
  std::map<std::string, std::string> corrections_rows;  // Corrections row id -> binding row id
  for (const auto& binding : plan_.bindings) {
    bindings.insert(binding.id.text());
    if (binding.live_mesh) corrections_rows.emplace(application::game_character_corrections_row_id(binding.id),
                                                    binding.id.text());
  }
  for (const auto& row : plan_.rows) {
    QTreeWidgetItem* item = nullptr;
    const auto corrections = corrections_rows.find(row.id);
    if (const auto binding = corrections != corrections_rows.end() ? items_.find(corrections->second) : items_.end();
        binding != items_.end()) {
      auto* sibling = binding->second;
      auto* parent = sibling->parent();
      item = new QTreeWidgetItem;
      if (parent) parent->insertChild(parent->indexOfChild(sibling) + 1, item);
      else report_->insertTopLevelItem(report_->indexOfTopLevelItem(sibling) + 1, item);
    } else {
      // Nest under the nearest ancestor that has a row of its own.
      QTreeWidgetItem* parent = nullptr;
      if (document.contains_node(row.source))
        for (auto id = document.parent_of(row.source); id && !parent; id = document.parent_of(*id))
          if (const auto found = items_.find(id->text()); found != items_.end()) parent = found->second;
      item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(report_);
    }
    item->setData(kInclude, Qt::UserRole, QString::fromStdString(row.id));
    item->setData(kObject, Qt::UserRole, QString::fromStdString(row.source.text()));
    item->setData(kStatus, Qt::UserRole, static_cast<int>(row.status));
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(kInclude, row.excluded ? Qt::Unchecked : Qt::Checked);
    item->setText(kObject, text_of(row.name));
    // The planner names a binding's method and mode ("Mesh, Live Mesh", "Weighted", ...).
    item->setText(kWhat, text_of(row.feature));
    const bool binding_row = bindings.contains(row.id);
    const bool corrections_row = corrections != corrections_rows.end();
    item->setText(kStatus, game_character_status_label(row.status));
    // GAME-040: the measured drift; "—" where a row can drift but has no measure yet.
    const bool can_drift = binding_row || corrections_row || row.status == GameCharacterStatus::converted ||
                           row.status == GameCharacterStatus::baked;
    item->setText(kDrift, row.drift ? drift_text(*row.drift) : can_drift ? QStringLiteral("—") : QString());
    item->setTextAlignment(kDrift, Qt::AlignRight | Qt::AlignVCenter);
    item->setText(kReason, text_of(row.reason));
    item->setToolTip(kReason, text_of(row.reason));  // the full reason of an elided row (report data)
    items_.emplace(row.id, item);
    if (QString::fromStdString(row.id) == selected) report_->setCurrentItem(item);
  }
  apply_filter();
  // Without a chosen row, the first blocking row shows its reason in the detail box.
  if (!report_->currentItem())
    for (const auto& row : plan_.rows)
      if (row.status == GameCharacterStatus::refused && !row.excluded && !items_.at(row.id)->isHidden()) {
        report_->setCurrentItem(items_.at(row.id));
        break;
      }
  report_->expandAll();
  report_->header()->setSectionResizeMode(kInclude, QHeaderView::ResizeToContents);
  report_->setColumnWidth(kObject, 170);
  report_->setColumnWidth(kWhat, 120);
  report_->setColumnWidth(kStatus, 110);
  report_->setColumnWidth(kDrift, 80);
  filling_ = false;
  refresh_status_marks();
  const auto refused = plan_.count(GameCharacterStatus::refused);
  if (plan_.rows.empty())  // GAME-045: no defined character in the document
    status_->setText(QStringLiteral("To export a character, right-click its Group or Bone and choose Animation › Define Character."));
  else if (refused == 1) status_->setText(QStringLiteral("1 Refused row blocks the export. Change it or clear its "
                                                         "checkbox to leave it out."));
  else if (refused > 1)
    status_->setText(QStringLiteral("%1 Refused rows block the export. Change them or clear their checkboxes to "
                                    "leave them out.").arg(refused));
  else status_->setText(QStringLiteral("Ready to export."));
  show_detail();
}

void GameCharacterExportWindow::apply_filter() {
  // GAME-040: rows of the chosen status; a parent of one stays as a grey context line without
  // check box or status, so the tree still reads. The counts always count every row.
  const auto wanted = filter_->currentData().toInt();
  if (wanted < 0) return;
  const auto keep = [&](const auto& self, QTreeWidgetItem* item) -> bool {
    bool child_kept = false;
    for (int i = 0; i < item->childCount(); ++i) child_kept = self(self, item->child(i)) || child_kept;
    const bool match = item->data(kStatus, Qt::UserRole).toInt() == wanted;
    if (!match && child_kept) {
      item->setData(kInclude, Qt::CheckStateRole, QVariant());
      item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
      item->setData(kInclude, kContextRole, true);
      for (const int column : {int(kStatus), int(kDrift), int(kReason)}) item->setText(column, QString());
      item->setToolTip(kReason, QString());
    }
    item->setHidden(!match && !child_kept);
    return match || child_kept;
  };
  for (int i = 0; i < report_->topLevelItemCount(); ++i) keep(keep, report_->topLevelItem(i));
  auto* current = report_->currentItem();
  if (current && (current->isHidden() || current->data(kInclude, kContextRole).toBool()))
    report_->setCurrentItem(nullptr);
}

void GameCharacterExportWindow::show_detail() {
  const auto* item = report_->currentItem();
  detail_row_->setVisible(item && state_ == State::checked);
  if (!item) return;
  const auto status = static_cast<GameCharacterStatus>(item->data(kStatus, Qt::UserRole).toInt());
  const auto reason = item->text(kReason);
  const auto id = item->data(kInclude, Qt::UserRole).toString().toStdString();
  const auto row = std::ranges::find(plan_.rows, id, &application::GameCharacterRow::id);
  // GAME-040: a measured drift in the document and in atlas pixels at the Atlas Scale.
  auto heading = game_character_status_label(status);
  QString drift;
  if (row != plan_.rows.end() && row->drift) {
    heading += QStringLiteral(", ") + drift_text(*row->drift);
    const auto scale = plan_.settings.atlas_scale;
    drift = QStringLiteral(" Largest difference %1 in the document, %2 atlas pixels at %3×")
                .arg(drift_text(*row->drift), QString::number(*row->drift * scale, 'g', 2), QString::number(scale));
    // Where it is largest: an Action frame, the rest pose, or a test pose of the corrections fit.
    if (!row->drift_action.empty())
      drift += QStringLiteral(", at frame %1 of %2.")
                   .arg(QString::number(row->drift_frame.value_or(0), 'g', 6), text_of(row->drift_action));
    else if (row->drift_frame)
      drift += QStringLiteral(", at the rest pose.");
    else
      drift += QStringLiteral(", at a test pose (a joint swept through its range, or a random pose).");
  }
  detail_->setText(QStringLiteral("<b>%1 — %2.</b> %3%4")
                       .arg(item->text(kObject).toHtmlEscaped(), heading, reason.toHtmlEscaped(), drift.toHtmlEscaped()));
  const auto source = item->data(kObject, Qt::UserRole).toString().toStdString();
  locate_button_->setEnabled(editor_.session.document().contains_node(core::Uuid{source}));
}

void GameCharacterExportWindow::save_report() {
  // GAME-040: every row (filtered out or not), as the bridge preflight and `vecto-cli --report` give them.
  FileBrowserRequest request;
  request.mode = FileBrowserMode::save;
  request.title = QStringLiteral("Save Report");
  request.filters = QStringLiteral("JSON (*.json)");
  request.current_path = folder_->text().trimmed();
  request.suggested_name = text_of(plan_.name.empty() ? std::string("character") : plan_.name) +
                           QStringLiteral("-report.json");
  request.confirm_overwrite = true;  // the shared Replace confirmation
  const auto chosen = run_file_browser(this, request);
  if (chosen.isEmpty()) return;
  const QJsonObject report{{"kind", "game_character"},
                           {"character", text_of(plan_.root.text())},
                           {"report", report_json(plan_)}};
  const auto json = QJsonDocument(report).toJson(QJsonDocument::Indented);
  const auto path = std::filesystem::path(QDir::toNativeSeparators(chosen).toStdU16String());
  try {
    // The file browser asked before replacing; publication itself never overwrites.
    std::error_code error;
    if (std::filesystem::exists(path, error)) std::filesystem::remove(path);
    application::publish_output(path, std::span(reinterpret_cast<const std::uint8_t*>(json.constData()),
                                                 static_cast<std::size_t>(json.size())));
  } catch (const std::exception& failure) {
    show_message(this, DialogTone::error, QStringLiteral("Report Not Saved"), QString::fromUtf8(failure.what()));
  }
}

void GameCharacterExportWindow::show_fit_progress() {
  // GAME-013/040: where the fit is, reported by the export worker (start_export). The bar shows
  // the steps over every fitted binding; the text names the binding and the joint being swept.
  if (!fit_state_ || state_ != State::running) return;
  application::GameCharacterFitProgress progress;
  {
    const std::scoped_lock lock(fit_state_->mutex);
    progress = fit_state_->progress;
  }
  if (progress.total == 0) return;
  // The overall fraction, in thousandths.
  progress_->setRange(0, 1000);
  progress_->setValue(static_cast<int>(1000.0 * double(std::min(progress.done, progress.total)) / double(progress.total)));
  const auto part = text_of(progress.part);
  if (progress.joint > 0)
    status_->setText(QStringLiteral("Fitting corrections: %1, joint %2 of %3 …").arg(part).arg(progress.joint).arg(progress.joints));
  else
    status_->setText(QStringLiteral("Fitting corrections: %1 …").arg(part));
  if (fitting_) preview_->set_running(true, status_->text());  // GAME-041: the preview's fit shows it in the view
}

}  // namespace vecto::ui::windows
