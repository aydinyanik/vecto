#include "print_artboard_thumbnails.hpp"
#include "../../renderer/output_preview.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QPainter>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QStyleOptionButton>
#include <algorithm>
#include <atomic>
#include <thread>

namespace vecto::ui::windows {
namespace {
class ThumbnailDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {144, 112}; }
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    painter->save();
    painter->setClipRect(option.rect);
    if (option.state.testFlag(QStyle::State_Selected))
      painter->fillRect(option.rect, option.palette.highlight());
    const auto icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    icon.paint(painter, option.rect.adjusted(22, 6, -6, -6), Qt::AlignCenter, QIcon::Normal);
    QStyleOptionButton check;
    check.rect = QRect(option.rect.topLeft() + QPoint(3, 4), QSize(16, 16));
    check.palette = option.palette;
    check.state = QStyle::State_Enabled |
        (index.data(Qt::CheckStateRole).toInt() == Qt::Checked ? QStyle::State_On : QStyle::State_Off);
    option.widget->style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &check, painter, option.widget);
    const int quantity = index.data(Qt::UserRole + 1).toInt();
    if (quantity > 1) {
      const QRect badge(option.rect.right() - 42, option.rect.bottom() - 22, 40, 20);
      painter->fillRect(badge, option.palette.window());
      painter->setPen(option.palette.windowText().color());
      painter->drawText(badge, Qt::AlignCenter, QStringLiteral("×%1").arg(quantity));
    }
    painter->restore();
  }
  bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                   const QModelIndex& index) override {
    bool toggle = false;
    if (event->type() == QEvent::MouseButtonPress) {
      suppress_release_ = false;
    } else if (event->type() == QEvent::MouseButtonDblClick) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      toggle = mouse->button() == Qt::LeftButton && option.rect.contains(mouse->position().toPoint());
      suppress_release_ = toggle;
    } else if (event->type() == QEvent::MouseButtonRelease) {
      if (suppress_release_) {
        suppress_release_ = false;
        return true;
      }
      const auto* mouse = static_cast<QMouseEvent*>(event);
      toggle = mouse->button() == Qt::LeftButton && option.rect.contains(mouse->position().toPoint());
    } else if (event->type() == QEvent::KeyPress) {
      toggle = static_cast<QKeyEvent*>(event)->key() == Qt::Key_Space;
    }
    if (!toggle) return false;
    return model->setData(index, index.data(Qt::CheckStateRole).toInt() == Qt::Checked
        ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
  }
 private:
  bool suppress_release_{};
};

// One bounded raster and one immutable capture in flight. Paper/layout edits
// never invalidate these source thumbnails or queue additional render work.
class Thumbnails final : public QObject {
 public:
  Thumbnails(core::EditorServices& editor, QListWidget& list)
      : QObject(&list), editor_(editor), list_(list) {
    timer_.setInterval(100);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
    timer_.start();
  }
  ~Thumbnails() override {
    worker_.request_stop();
    if (worker_.joinable()) worker_.join();
  }
 private:
  void poll() {
    if (worker_.joinable()) {
      if (!finished_.load()) return;
      worker_.join();
      if (!image_.isNull() && active_ < list_.count()) {
        QImage tile(128, 104, QImage::Format_ARGB32_Premultiplied);
        tile.fill(Qt::transparent);
        QPainter painter(&tile);
        const auto size = image_.size().scaled(116, 92, Qt::KeepAspectRatio);
        const QRect rect(QPoint((128 - size.width()) / 2, (104 - size.height()) / 2), size);
        painter.fillRect(rect, Qt::white);
        painter.drawImage(rect, image_);
        painter.end();
        const QSignalBlocker block(&list_);
        list_.item(active_)->setIcon(QPixmap::fromImage(tile));
      }
    }
    const auto revision = editor_.session.document().mutation_revision();
    const auto session = editor_.session.document_session_generation();
    const auto frame = editor_.timeline.current_frame();
    if (revision != revision_ || session != session_ || frame != frame_) {
      revision_ = revision;
      session_ = session;
      frame_ = frame;
      next_ = 0;
    }
    // A 200-artboard job is the supported print bound; raster cache < 11 MiB.
    if (next_ >= std::min(list_.count(), 200)) return;
    active_ = next_++;
    const auto id = list_.item(active_)->data(Qt::UserRole).toString();
    const auto& boards = editor_.session.document().artboards();
    const auto board = std::find_if(boards.begin(), boards.end(), [&](const auto& value) {
      return QString::fromStdString(value.id.text()) == id;
    });
    if (board == boards.end()) return;
    try {
      core::RasterExportPreset preset;
      preset.format = core::OutputFormat::png;
      preset.scale = std::min(128.0 / board->width, 128.0 / board->height);
      auto capture = application::capture_output(editor_, board->id, preset);
      image_ = {};
      finished_ = false;
      worker_ = std::jthread([this, capture = std::move(capture)](std::stop_token stop) mutable {
        try {
          const auto result = renderer::render_output_preview(capture, stop);
          image_ = QImage::fromData(result.png.data(), static_cast<int>(result.png.size()), "PNG");
        } catch (const std::exception&) {
          // A failed thumbnail never changes print eligibility or output state.
        }
        finished_ = true;
      });
    } catch (const std::exception&) {
      // Capture can fail if an artboard or its resources disappeared.
    }
  }
  core::EditorServices& editor_;
  QListWidget& list_;
  QTimer timer_;
  std::jthread worker_;
  std::atomic<bool> finished_{true};
  QImage image_;
  std::uint64_t revision_{}, session_{};
  std::int64_t frame_{};
  int active_{}, next_{};
};
}
void attach_print_artboard_thumbnails(core::EditorServices& editor, QListWidget& list) {
  list.setItemDelegate(new ThumbnailDelegate(&list));
  new Thumbnails(editor, list);
}
}
