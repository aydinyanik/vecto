#include "size_preview_panel.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "color_picker_support.hpp"
#include "property_reset.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QTextDocument>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {

// The tiles: one per render setting, wrapped into rows, painted with hard pixels.
class SizePreviewTiles final : public QWidget {
 public:
  struct Tile final {
    QString name;
    QString size;
    QString note;   // Failure text, or "Updates on release".
    QImage image;   // Null when the frame failed.
    QRect bounds;   // Laid out by layout().
  };

  explicit SizePreviewTiles(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("SizePreviewTiles"));
    setMouseTracking(true);
  }

  void set_tiles(std::vector<Tile> tiles) {
    tiles_ = std::move(tiles);
    relayout();
  }
  void set_note(const QString& note) {
    for (auto& tile : tiles_) if (!tile.image.isNull()) tile.note = note;
    update();
  }
  void set_zoom(int zoom) {
    zoom_ = std::max(zoom, 1);
    relayout();
  }
  void set_dark_checker(bool dark) {
    dark_checker_ = dark;
    update();
  }
  [[nodiscard]] int heightForWidth(int width) const override { return layout_height(width); }
  [[nodiscard]] bool hasHeightForWidth() const override { return true; }

 protected:
  void resizeEvent(QResizeEvent*) override { relayout(); }

  // The tile under the pointer names itself in the hover help; the catalogued text
  // follows. Set on move so the shared help system shows it like any tooltip.
  void mouseMoveEvent(QMouseEvent* event) override {
    QString text;
    for (const auto& tile : tiles_) {
      if (!tile.bounds.contains(event->position().toPoint())) continue;
      text = tile.size.isEmpty() ? tile.name : QStringLiteral("%1 · %2").arg(tile.name, tile.size);
      if (!tile.note.isEmpty()) text += QStringLiteral("\n") + tile.note;
      text += QStringLiteral("\n\n") + attribute_tooltip(QStringLiteral("SizePreviewTile"));
      // Rich text so Qt wraps the description instead of one long line.
      text = Qt::convertFromPlainText(text, Qt::WhiteSpaceNormal);
      break;
    }
    if (text != toolTip()) setToolTip(text);
    QWidget::mouseMoveEvent(event);
  }

  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const auto text = palette().color(QPalette::WindowText);
    const auto muted = palette().color(QPalette::PlaceholderText);
    const auto ratio = devicePixelRatioF();
    for (const auto& tile : tiles_) {
      const auto image_rect = image_bounds(tile);
      if (!tile.image.isNull()) {
        QPainterPath clip;
        clip.addRect(image_rect);
        paint_checkerboard(painter, clip, image_rect, 8, dark_checker_);
        // Nearest sampling: each output pixel stays a hard square.
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.drawImage(QRectF(image_rect.topLeft(), QSizeF(tile.image.width() * zoom_ / ratio,
                                                              tile.image.height() * zoom_ / ratio)),
                          tile.image);
      }
      // Name, then size, then any note, one line each.
      const auto line = [&](int index, const QString& value, const QColor& color) {
        if (value.isEmpty()) return;
        painter.setPen(color);
        const QRect area(tile.bounds.left(), image_rect.bottom() + kGap + index * kLabelHeight,
                         tile.bounds.width(), kLabelHeight);
        painter.drawText(area, Qt::AlignLeft | Qt::AlignTop | Qt::TextSingleLine,
                         fontMetrics().elidedText(value, Qt::ElideRight, area.width()));
      };
      line(0, tile.name, text);
      line(1, tile.size, muted);
      line(2, tile.note, muted);
    }
  }

 private:
  static constexpr int kMargin = 8;
  static constexpr int kGap = 4;
  static constexpr int kLabelHeight = 16;
  static constexpr int kMinimumTile = 48;

  [[nodiscard]] QSize image_size(const Tile& tile) const {
    if (tile.image.isNull()) return {kMinimumTile, kMinimumTile};
    // True size: one output pixel per physical screen pixel, times the zoom.
    const auto ratio = devicePixelRatioF();
    return {std::max(1, int(std::ceil(tile.image.width() * zoom_ / ratio))),
            std::max(1, int(std::ceil(tile.image.height() * zoom_ / ratio)))};
  }
  [[nodiscard]] QRect image_bounds(const Tile& tile) const { return {tile.bounds.topLeft(), image_size(tile)}; }

  int place(int width, bool apply) {
    int x = kMargin;
    int y = kMargin;
    int row_height = 0;
    for (auto& tile : tiles_) {
      const auto image = image_size(tile);
      const int tile_width = std::max(image.width(), 120);
      const int tile_height = image.height() + kGap + kLabelHeight * 3;
      if (x > kMargin && x + tile_width > width - kMargin) {
        x = kMargin;
        y += row_height + kMargin;
        row_height = 0;
      }
      if (apply) tile.bounds = QRect(x, y, tile_width, tile_height);
      x += tile_width + kMargin;
      row_height = std::max(row_height, tile_height);
    }
    return y + row_height + kMargin;
  }
  [[nodiscard]] int layout_height(int width) const {
    return const_cast<SizePreviewTiles*>(this)->place(width, false);
  }
  void relayout() {
    const int height = place(width(), true);
    setMinimumHeight(height);
    updateGeometry();
    update();
  }

  std::vector<Tile> tiles_;
  int zoom_{1};
  bool dark_checker_{true};
};

SizePreviewPanel::SizePreviewPanel(core::EditorServices& editor, std::function<void()> open_render_settings,
                                   QWidget* parent)
    : QWidget(parent), editor_(editor) {
  setObjectName(QStringLiteral("SizePreviewPanel"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->setSpacing(6);

  auto* header = new QHBoxLayout;
  header->setSpacing(6);
  auto* zoom_label = new QLabel(QStringLiteral("Zoom"), this);
  zoom_ = new QComboBox(this);
  zoom_->setObjectName(QStringLiteral("SizePreviewZoom"));
  zoom_->setAccessibleName(QStringLiteral("Size preview zoom"));
  zoom_->addItems({QStringLiteral("1×"), QStringLiteral("2×"), QStringLiteral("4×"), QStringLiteral("8×")});
  bind_combo_default(zoom_, 0);
  bind_attribute_help(zoom_);
  zoom_label->setBuddy(zoom_);
  header->addWidget(zoom_label);
  header->addWidget(zoom_);
  header->addStretch(1);
  layout->addLayout(header);

  message_ = new QLabel(this);
  message_->setObjectName(QStringLiteral("SizePreviewMessage"));
  message_->setWordWrap(true);
  message_->hide();
  layout->addWidget(message_);
  open_settings_ = new QPushButton(QStringLiteral("Render Settings…"), this);
  open_settings_->setObjectName(QStringLiteral("SizePreviewOpenRenderSettings"));
  bind_attribute_help(open_settings_);
  open_settings_->hide();
  layout->addWidget(open_settings_, 0, Qt::AlignLeft);

  tiles_ = new SizePreviewTiles(this);
  scroll_ = new QScrollArea(this);
  scroll_->setObjectName(QStringLiteral("SizePreviewScroll"));
  scroll_->setWidgetResizable(true);
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setWidget(tiles_);
  layout->addWidget(scroll_, 1);

  connect(zoom_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int row) {
    static constexpr std::array kZooms{1, 2, 4, 8};
    tiles_->set_zoom(kZooms[static_cast<std::size_t>(std::clamp(row, 0, 3))]);
  });
  connect(open_settings_, &QPushButton::clicked, this, [open = std::move(open_render_settings)] {
    if (open) open();
  });
  // Follows edits, the playhead and the active artboard while the panel is visible.
  timer_.setInterval(33);
  connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
}

SizePreviewPanel::~SizePreviewPanel() = default;

void SizePreviewPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  requested_.reset();
  timer_.start();
  tick();
}

void SizePreviewPanel::hideEvent(QHideEvent* event) {
  QWidget::hideEvent(event);
  timer_.stop();
  job_.clear();
  requested_.reset();
}

void SizePreviewPanel::show_message(const QString& text, bool offer_render_settings) {
  message_->setText(text);
  message_->setVisible(!text.isEmpty());
  open_settings_->setVisible(offer_render_settings);
  scroll_->setVisible(text.isEmpty());
}

void SizePreviewPanel::tick() {
  // A dock behind another tab stays shown for Qt and receives no hide event. Only an
  // empty visible region tells that no part of this panel is on screen; rendering
  // every edit and playback frame for it would be wasted work.
  if (visibleRegion().isEmpty()) {
    if (requested_) {
      job_.clear();
      requested_.reset();
    }
    return;
  }
  collect();
  const auto transparency = editor_.session.transparency_background();
  tiles_->set_dark_checker(transparency == core::TransparencyBackground::checkerboard_dark ||
                           transparency == core::TransparencyBackground::black);
  if (!editor_.session.document_open()) {
    show_message(QStringLiteral("No artboard"), false);
    return;
  }
  const auto& document = editor_.session.displayed_document();
  // Render settings come from the authored document: they change without re-evaluating.
  const auto& authored = editor_.session.document();
  const auto* board = authored.find_artboard(editor_.session.active_artboard_id());
  if (!board || !document.find_artboard(board->id)) {
    show_message(QStringLiteral("No artboard"), false);
    return;
  }
  const Key key{editor_.session.document_session_generation(), document.mutation_revision(),
                authored.mutation_revision(), editor_.frame.scene().generation, editor_.timeline.current_frame(),
                board->id, core::artboard_render_values(*board), board->render_settings};
  const bool editing = editor_.session.transaction_active();
  if (requested_ == key && !(deferred_ && !editing)) return;
  request(*board);
  requested_ = key;
}

void SizePreviewPanel::request(const core::ArtboardIntent& board) {
  std::vector<OutputPreviewJob::Request> requests;
  std::uint64_t pixels = 0;
  std::vector<std::pair<QString, QString>> failures;
  for (const auto& setting : board.render_settings) {
    const auto values = core::render_setting_values(board, setting);
    if (!core::raster_pixel_output(values.output_preset.format)) continue;
    try {
      auto request = capture_output_preview_request(editor_, board, setting);
      request.display_rgba = true;
      pixels += std::uint64_t(request.snapshot.size.width) * request.snapshot.size.height;
      requests.push_back(std::move(request));
    } catch (const std::exception& error) {
      failures.emplace_back(QString::fromStdString(setting.name), QString::fromStdString(error.what()));
    }
  }
  if (failures != failures_) {
    failures_ = std::move(failures);
    shown_.reset();  // Rebuild the tiles with the new failures.
  }
  if (requests.empty()) {
    show_message(failures_.empty() ? QStringLiteral("Add a render setting to preview its size")
                                   : failures_.front().second,
                 failures_.empty());
    job_.clear();
    shown_.reset();
    return;
  }
  show_message({}, false);
  // Large sets wait for the edit to end so dragging stays responsive.
  deferred_ = pixels > kLiveBudgetPixels && editor_.session.transaction_active();
  if (deferred_) {
    tiles_->set_note(QStringLiteral("Updates on release"));
    return;
  }
  job_.request(std::move(requests));
}

void SizePreviewPanel::collect() {
  const auto frames = job_.frames();
  if (!frames || frames == shown_) return;
  shown_ = frames;
  std::vector<SizePreviewTiles::Tile> tiles;
  tiles.reserve(frames->size() + failures_.size());
  for (const auto& frame : *frames) {
    SizePreviewTiles::Tile tile;
    tile.name = QString::fromStdString(frame.name);
    tile.size = QStringLiteral("%1 × %2 px").arg(frame.width).arg(frame.height);
    if (frame.upscale > 1) {
      tile.size += QStringLiteral(" → %1 × %2").arg(frame.width * frame.upscale).arg(frame.height * frame.upscale);
    }
    if (frame.rgba8 && !frame.rgba8->empty()) {
      tile.image = QImage(frame.rgba8->data(), int(frame.width), int(frame.height), int(frame.width) * 4,
                          QImage::Format_RGBA8888_Premultiplied).copy();
    } else {
      tile.note = QString::fromStdString(frame.error);
    }
    tiles.push_back(std::move(tile));
  }
  for (const auto& [name, reason] : failures_) {
    SizePreviewTiles::Tile tile;
    tile.name = name;
    tile.note = reason;
    tiles.push_back(std::move(tile));
  }
  tiles_->set_tiles(std::move(tiles));
}

}  // namespace vecto::ui::windows
