#include "separations_preview_panel.hpp"

#include "../../application/pdf_separation_job.hpp"
#include "attribute_help.hpp"
#include "canvas_separation_preview.hpp"
#include "ui_icons.hpp"

#include <QtCore/QEvent>
#include <QtCore/QSignalBlocker>
#include <QtGui/QPainter>
#include <QtGui/QPixmap>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr int kNameRole = Qt::UserRole + 1;
// The first row stands for the four process plates together.
const QString kProcessRow = QStringLiteral("\x01process");

// A small swatch of a plate's ink: artwork color, independent of the interface theme.
QIcon plate_swatch(const std::array<float, 4>& cmyk, qreal ratio) {
  const auto channel = [&](float ink) {
    return static_cast<int>(std::lround(255.0 * (1.0 - ink) * (1.0 - cmyk[3])));
  };
  QPixmap pixmap(QSize(12, 12) * ratio);
  pixmap.setDevicePixelRatio(ratio);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setPen(QColor(128, 128, 128));
  painter.setBrush(QColor(channel(cmyk[0]), channel(cmyk[1]), channel(cmyk[2])));
  painter.drawRect(QRectF(0.5, 0.5, 11, 11));
  return QIcon(pixmap);
}

QString mode_label(core::PdfColorMode mode) {
  return mode == core::PdfColorMode::cmyk_process ? QStringLiteral("CMYK · Spots to process")
                                                  : QStringLiteral("CMYK · Preserve inks and overprint");
}

QString percent(float ink) {
  return QStringLiteral("%1%").arg(std::lround(ink * 100.0f));
}

}  // namespace

SeparationsPreviewPanel::SeparationsPreviewPanel(CanvasSeparationPreview& preview, QWidget* parent)
    : QWidget(parent), preview_(preview) {
  setObjectName(QStringLiteral("SeparationsPreviewPanel"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(8, 8, 8, 8);
  layout->setSpacing(6);

  enabled_ = new QCheckBox(QStringLiteral("Overprint Preview"), this);
  enabled_->setObjectName(QStringLiteral("SeparationsOverprintPreview"));
  bind_attribute_help(enabled_);
  layout->addWidget(enabled_);

  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("SeparationsStatus"));
  status_->setWordWrap(true);
  bind_attribute_help(status_);
  layout->addWidget(status_);

  plates_ = new QTreeWidget(this);
  plates_->setObjectName(QStringLiteral("SeparationsPlates"));
  plates_->setColumnCount(3);
  plates_->setHeaderHidden(true);
  plates_->setRootIsDecorated(false);
  plates_->setUniformRowHeights(true);
  plates_->setSelectionMode(QAbstractItemView::NoSelection);
  plates_->setFocusPolicy(Qt::NoFocus);
  plates_->header()->setStretchLastSection(false);
  plates_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  plates_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  plates_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  bind_attribute_help(plates_);
  layout->addWidget(plates_, 1);

  total_ = new QLabel(this);
  total_->setObjectName(QStringLiteral("SeparationsTotalInk"));
  bind_attribute_help(total_);
  layout->addWidget(total_);

  notes_ = new QLabel(this);
  notes_->setObjectName(QStringLiteral("SeparationsNotes"));
  notes_->setWordWrap(true);
  notes_->setForegroundRole(QPalette::PlaceholderText);
  bind_attribute_help(notes_);
  layout->addWidget(notes_);

  connect(enabled_, &QCheckBox::toggled, this, [this](bool on) { preview_.set_enabled(on); });
  connect(plates_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
    if (column == 0) toggle(item);
  });
  connect(plates_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) { toggle(item); });
  preview_.changed = [this] { refresh(); };
  refresh();
}

void SeparationsPreviewPanel::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (plates_ && (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)) {
    icon_rows_.clear();
    update_icons();
  }
}

void SeparationsPreviewPanel::toggle(QTreeWidgetItem* item) {
  if (!item || !preview_.enabled()) return;
  const auto name = item->data(0, kNameRole).toString();
  if (name == kProcessRow) {
    // Shows all process plates unless every one is already shown.
    const auto& result = preview_.result();
    if (!result) return;
    bool all = true;
    for (const auto& plate : result->plates.plates)
      if (plate.process) all = all && preview_.plate_visible(plate.name);
    for (const auto& plate : result->plates.plates)
      if (plate.process) preview_.set_plate_visible(plate.name, !all);
    return;
  }
  const auto plate = name.toStdString();
  preview_.set_plate_visible(plate, !preview_.plate_visible(plate));
}

void SeparationsPreviewPanel::rebuild_rows() {
  plates_->clear();
  names_.clear();
  icon_rows_.clear();
  const auto& result = preview_.result();
  if (!result) return;
  const auto ratio = devicePixelRatioF();
  auto* process = new QTreeWidgetItem(plates_);
  process->setText(1, QStringLiteral("CMYK"));
  process->setData(0, kNameRole, kProcessRow);
  process->setIcon(1, plate_swatch({0.6f, 0.4f, 0.4f, 0.2f}, ratio));
  for (const auto& plate : result->plates.plates) {
    auto* item = new QTreeWidgetItem(plates_);
    item->setText(1, QString::fromStdString(plate.name));
    item->setData(0, kNameRole, QString::fromStdString(plate.name));
    item->setIcon(1, plate_swatch(plate.appearance_cmyk, ratio));
    item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    names_.push_back(plate.name);
  }
}

void SeparationsPreviewPanel::update_icons() {
  const auto tint = palette().color(QPalette::WindowText).name().toLatin1();
  const auto muted = palette().color(QPalette::PlaceholderText).name().toLatin1();
  const auto& result = preview_.result();
  std::vector<bool> shown_rows;
  for (int row = 0; row < plates_->topLevelItemCount(); ++row) {
    const auto name = plates_->topLevelItem(row)->data(0, kNameRole).toString();
    bool shown = true;
    if (name == kProcessRow) {
      if (result)
        for (const auto& plate : result->plates.plates)
          if (plate.process) shown = shown && preview_.plate_visible(plate.name);
    } else {
      shown = preview_.plate_visible(name.toStdString());
    }
    shown_rows.push_back(shown);
  }
  // Cursor readouts refresh often; icons change only with visibility or the theme.
  if (shown_rows == icon_rows_ && tint == icon_tint_) return;
  icon_rows_ = shown_rows;
  icon_tint_ = tint;
  const auto ratio = devicePixelRatioF();
  for (int row = 0; row < plates_->topLevelItemCount(); ++row) {
    const bool shown = shown_rows[static_cast<std::size_t>(row)];
    plates_->topLevelItem(row)->setIcon(0, ui_icon(shown ? QStringView(u"eye") : QStringView(u"eye-closed"),
                                                   {16, 16}, shown ? tint : muted, ratio));
  }
}

void SeparationsPreviewPanel::refresh() {
  const bool on = preview_.enabled();
  if (enabled_->isChecked() != on) {
    const QSignalBlocker block(enabled_);
    enabled_->setChecked(on);
  }
  const auto& result = preview_.result();
  std::vector<std::string> names;
  if (on && result)
    for (const auto& plate : result->plates.plates) names.push_back(plate.name);
  if (names != names_ || (names.empty() && plates_->topLevelItemCount())) rebuild_rows();
  plates_->setEnabled(on && result);
  update_icons();

  QString status;
  if (!on) status = QStringLiteral("Off. Turn on Overprint Preview to show the printing plates on the canvas.");
  else if (!preview_.error().empty()) status = QString::fromStdString(preview_.error());
  else if (!result) status = QStringLiteral("Separating…");
  else {
    status = mode_label(result->mode) + QStringLiteral(" · ") +
             (result->output_condition.empty() ? QStringLiteral("Uncalibrated CMYK")
                                               : QString::fromStdString(result->output_condition));
    if (result->rgb_setting) status += QStringLiteral("\nThe render setting exports RGB; previewed as CMYK.");
    if (preview_.busy()) status += QStringLiteral("\nUpdating…");
  }
  status_->setText(status);

  const auto inks = on && result ? preview_.cursor_inks() : std::vector<float>{};
  float total = 0;
  for (int row = 0; row < plates_->topLevelItemCount(); ++row) {
    auto* item = plates_->topLevelItem(row);
    const auto plate = static_cast<std::size_t>(row) - 1;  // Row 0 is the CMYK row.
    if (row == 0 || plate >= inks.size()) {
      item->setText(2, row == 0 || inks.empty() ? QString() : QStringLiteral("–"));
      continue;
    }
    item->setText(2, percent(inks[plate]));
    total += inks[plate];
  }
  total_->setVisible(on && result);
  total_->setText(inks.empty() ? QStringLiteral("Total ink: –")
                               : QStringLiteral("Total ink: %1").arg(percent(total)));

  QStringList notes;
  if (on && result) {
    std::size_t blockers = 0;
    for (const auto& finding : result->findings)
      if (finding.severity == application::PdfFinding::Severity::blocker) ++blockers;
    if (blockers)
      notes << QStringLiteral("PDF export is blocked by %1 preflight finding(s); see Render Settings.").arg(blockers);
    notes << QStringLiteral("Spot inks show in their alternate colors.");
    for (const auto& note : result->plates.approximations) notes << QString::fromStdString(note);
  }
  notes_->setText(notes.join(QLatin1Char('\n')));
  notes_->setVisible(!notes.isEmpty());
}

}  // namespace vecto::ui::windows
