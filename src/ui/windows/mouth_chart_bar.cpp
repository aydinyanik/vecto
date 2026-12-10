#include "mouth_chart_bar.hpp"
#include "mouth_chart_menu.hpp"
#include "timeline_visibility_table.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QMimeData>
#include <QtGui/QDrag>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QShortcut>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::ui::windows {
namespace {
const auto kPhonemeMime = QStringLiteral("application/x-vecto-phoneme");

class PhonemeChip final : public QToolButton {
 public:
  PhonemeChip(std::size_t index, QWidget* parent) : QToolButton(parent), index_(index) {}

 protected:
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) press_ = event->position();
    QToolButton::mousePressEvent(event);
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (press_ && (event->buttons() & Qt::LeftButton) &&
        (event->position() - *press_).manhattanLength() >= QApplication::startDragDistance()) {
      press_.reset();
      setDown(false);
      auto* drag = new QDrag(this);
      auto* data = new QMimeData;
      data->setData(kPhonemeMime, QByteArray::number(qulonglong(index_)));
      drag->setMimeData(data);
      drag->setPixmap(grab());
      drag->exec(Qt::CopyAction);
      return;
    }
    QToolButton::mouseMoveEvent(event);
  }
  void mouseReleaseEvent(QMouseEvent* event) override {
    press_.reset();
    QToolButton::mouseReleaseEvent(event);
  }

 private:
  std::size_t index_;
  std::optional<QPointF> press_;
};
}  // namespace

MouthChartBar::MouthChartBar(core::EditorServices& editor, TimelineVisibilityTable& table,
                             std::function<void(core::ActionResult)> command, std::function<bool()> available,
                             QWidget* shortcut_scope, QWidget* parent)
    : QWidget(parent), editor_(editor), table_(table), command_(std::move(command)), available_(std::move(available)),
      thumbnails_(editor, this) {
  setObjectName(QStringLiteral("timelineMouthChartBar"));
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(4, 2, 4, 2);
  row->setSpacing(3);
  auto* title = new QLabel(QStringLiteral("Lip-sync"), this);
  title->setToolTip(QStringLiteral("Keys 1-9 and 0 place a mouth at the playhead and advance; drag a mouth onto the Dope Sheet"));
  row->addWidget(title);
  chips_layout_ = new QHBoxLayout;
  chips_layout_->setSpacing(3);
  row->addLayout(chips_layout_);
  row->addStretch(1);
  auto* audition = new QToolButton(this);
  audition->setObjectName(QStringLiteral("timelineMouthAudition"));
  audition->setText(QStringLiteral("Audition"));
  audition->setToolTip(QStringLiteral("Play the audio under the selected exposures, or the exposure at the playhead, once"));
  connect(audition, &QToolButton::clicked, this, [this] { command_(audition_drawing_timing(editor_)); });
  row->addWidget(audition);
  auto* chart = new QToolButton(this);
  chart->setObjectName(QStringLiteral("timelineMouthChartMenu"));
  chart->setText(QStringLiteral("Chart"));
  chart->setToolTip(QStringLiteral("Assign mouths, rename or add phonemes, and pick the dialogue audio"));
  connect(chart, &QToolButton::clicked, this, [this, chart] {
    QMenu menu(this);
    populate_mouth_chart_menu(menu, editor_, layer_, thumbnails_, command_);
    menu.exec(chart->mapToGlobal(QPoint(0, chart->height())));
  });
  row->addWidget(chart);
  for (std::size_t i = 0; i < keys_.size(); ++i) {
    keys_[i] = new QShortcut(QKeySequence(Qt::Key_0 + int((i + 1) % 10)), shortcut_scope);
    keys_[i]->setContext(Qt::WidgetWithChildrenShortcut);
    connect(keys_[i], &QShortcut::activated, this, [this, i] { place(i, editor_.timeline.current_frame(), true); });
  }
  thumbnails_.updated = [this] { update_icons(); };
  table_.viewport()->setAcceptDrops(true);
  table_.viewport()->installEventFilter(this);
  hide();
}

std::optional<core::Uuid> MouthChartBar::chart_layer() const {
  for (const auto& layer : editor_.drawing_layers.selected_drawing_layers())
    if (const auto* group = editor_.session.document().find_group(layer); group->drawing_sheet->mouth_chart) return layer;
  return std::nullopt;
}

void MouthChartBar::refresh() {
  const auto layer = available_() ? chart_layer() : std::nullopt;
  for (auto* key : keys_) key->setEnabled(layer.has_value());
  setVisible(layer.has_value());
  if (!layer) { shown_.reset(); return; }
  const auto& chart = *editor_.session.document().find_group(*layer)->drawing_sheet->mouth_chart;
  if (*layer == layer_ && shown_ == chart) return;
  layer_ = *layer;
  shown_ = chart;
  rebuild();
}

void MouthChartBar::rebuild() {
  if (!shown_) return;
  // Chips can be rebuilt from inside their own signals, so delete them later.
  for (auto* chip : chips_) { chips_layout_->removeWidget(chip); chip->hide(); chip->deleteLater(); }
  chips_.clear();
  for (std::size_t i = 0; i < shown_->phonemes.size(); ++i) {
    const auto& phoneme = shown_->phonemes[i];
    auto* chip = new PhonemeChip(i, this);
    chip->setObjectName(QStringLiteral("timelineMouthPhoneme"));
    const auto label = QString::fromStdString(phoneme.label);
    chip->setText(i < 10 ? QStringLiteral("%1 %2").arg((i + 1) % 10).arg(label) : label);
    chip->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    chip->setIconSize(QSize(22, 22));
    chip->setToolTip(phoneme.drawing.text().empty() ? QStringLiteral("Right-click to assign a drawing to %1").arg(label)
                                                    : QStringLiteral("Place %1 at the playhead, or drag it onto the Dope Sheet").arg(label));
    chip->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(chip, &QToolButton::clicked, this, [this, i] { place(i, editor_.timeline.current_frame(), true); });
    connect(chip, &QWidget::customContextMenuRequested, this, [this, chip, i](QPoint at) {
      QMenu menu(this);
      populate_phoneme_menu(menu, editor_, layer_, i, thumbnails_, command_);
      menu.exec(chip->mapToGlobal(at));
    });
    chips_layout_->addWidget(chip);
    chips_.push_back(chip);
  }
  update_icons();
}

void MouthChartBar::update_icons() {
  for (std::size_t i = 0; shown_ && i < chips_.size() && i < shown_->phonemes.size(); ++i) {
    const auto& drawing = shown_->phonemes[i].drawing;
    const auto pixmap = drawing.text().empty() ? QPixmap{} : thumbnails_.thumbnail(drawing, DrawingThumbnails::kSmall);
    chips_[i]->setIcon(pixmap.isNull() ? QIcon{} : QIcon(pixmap));
  }
}

void MouthChartBar::place(std::size_t index, std::int32_t frame, bool advance) {
  if (!isVisible()) return;
  auto result = editor_.drawing_layers.place_mouth_phoneme(layer_, index, frame);
  if (result.ok && advance) {
    const auto next = std::min<std::int64_t>(std::int64_t(frame) + std::max(1, editor_.drawing_layers.drawing_session().exposure),
                                             editor_.timeline.active_timeline().playback_end);
    if (next > frame) editor_.timeline.set_current_frame(std::int32_t(next));
  }
  command_(result);
}

bool MouthChartBar::eventFilter(QObject* watched, QEvent* event) {
  const auto type = event->type();
  if (watched != table_.viewport() || (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::Drop))
    return false;
  // The table's own drop handling writes items into the Dope Sheet, so every drag ends here.
  // DragEnter must accept, or Qt stops sending the moves that find the row.
  auto* drop = static_cast<QDropEvent*>(event);
  const int row = table_.rowAt(int(drop->position().y()));
  const bool over_layer = row >= 0 && std::size_t(row) < table_.rows().size() &&
      table_.rows()[std::size_t(row)].owner == layer_ && !table_.rows()[std::size_t(row)].track;
  const bool accepted = isVisible() && drop->mimeData()->hasFormat(kPhonemeMime) && (type == QEvent::DragEnter || over_layer);
  if (!accepted) { drop->ignore(); return true; }
  drop->acceptProposedAction();
  if (type == QEvent::Drop)
    place(std::size_t(drop->mimeData()->data(kPhonemeMime).toULongLong()),
          std::int32_t(std::floor(table_.frameAt(drop->position().x()))), false);
  return true;
}
}  // namespace vecto::ui::windows
