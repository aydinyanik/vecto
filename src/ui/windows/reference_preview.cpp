#include "reference_preview.hpp"
#include "sound_audio_plot.hpp"
#include "ui_theme.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QCloseEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QSlider>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
class ReferencePreviewCanvas final : public QWidget {
 public:
  explicit ReferencePreviewCanvas(QWidget* parent) : QWidget(parent) { setObjectName("referencePreviewCanvas"); setMinimumSize(80, 70); }
  QImage image;
  std::shared_ptr<const alembic::PreviewScene> scene;
  void fit() { zoom_ = 1; pan_ = {}; yaw_ = -.55; pitch_ = .3; update(); }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this); painter.fillRect(rect(), theme_color("#191b20"));
    if (scene) { paint_reference_scene(painter, rect().adjusted(8, 12, -8, -8), *scene, yaw_, pitch_, zoom_, pan_); return; }
    if (image.isNull()) return;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto size = QSizeF(image.size()).scaled(sizeHintForImage(), Qt::KeepAspectRatio) * zoom_;
    const QRectF target(QPointF(rect().center()) + pan_ - QPointF(size.width()/2, size.height()/2), size);
    painter.save(); painter.setClipRect(target);
    for (int y = 0; y < height(); y += 12) for (int x = 0; x < width(); x += 12)
      painter.fillRect(x, y, 12, 12, theme_color((x/12 + y/12) % 2 ? "#282b32" : "#202329"));
    painter.restore(); painter.drawImage(target, image);
  }
  void mousePressEvent(QMouseEvent* event) override { drag_ = event->position(); event->accept(); }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (event->buttons() == Qt::NoButton) return;
    const auto delta = event->position() - drag_; drag_ = event->position();
    if (scene && (event->buttons() & Qt::LeftButton) && !(event->modifiers() & Qt::ShiftModifier)) {
      yaw_ += delta.x() * .012; pitch_ = std::clamp(pitch_ + delta.y() * .012, -1.55, 1.55);
    } else pan_ += delta;
    update(); event->accept();
  }
  void wheelEvent(QWheelEvent* event) override { zoom_ = std::clamp(zoom_ * std::exp(event->angleDelta().y() * .0015), .1, 20.0); update(); event->accept(); }
  void mouseDoubleClickEvent(QMouseEvent*) override { fit(); }
 private:
  QSizeF sizeHintForImage() const { return {double(std::max(1, width()-16)), double(std::max(1, height()-16))}; }
  QPointF drag_, pan_;
  double yaw_{-.55}, pitch_{.3}, zoom_{1};
};
namespace {
QString clock_text(double seconds) {
  const auto total = static_cast<int>(std::max(0.0, seconds));
  return QString("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}
}
ReferencePreview::ReferencePreview(QWidget* parent) : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint) {
  setObjectName("referencePreview"); setWindowTitle("Reference preview"); setAccessibleName("Reference preview");
  setFocusPolicy(Qt::StrongFocus);
  setStyleSheet("#referencePreview{background:#191b20;border:1px solid #454a54;border-radius:10px;}"
    "#referencePreviewTransport QToolButton{color:#e4e7ed;background:#30343d;border:0;border-radius:5px;padding:4px;}"
    "#referencePreviewTransport QToolButton:hover{background:#454b57;}"
    "#referencePreviewTransport QToolButton:focus{background:#454b57;}"
    "QLabel{color:#b8bfcc;background:transparent;font-size:11px;}"
    "QSlider::groove:horizontal{height:3px;background:#424854;border-radius:1px;}"
    "QSlider::sub-page:horizontal{background:#8eb8d9;}"
    "QSlider::handle:horizontal{width:9px;margin:-3px 0;background:#dce6f0;border-radius:4px;}");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(6, 6, 6, 7); layout->setSpacing(4);
  canvas_ = new ReferencePreviewCanvas(this); canvas_->setToolTip("Drag to pan · Wheel to zoom · Double-click to fit"); layout->addWidget(canvas_, 1);
  waveform_ = new SoundAudioPlot(this); waveform_->setObjectName("referencePreviewWaveform"); waveform_->hide();
  layout->addWidget(waveform_, 1);
  status_ = new QLabel("Loading preview…", this); status_->setWordWrap(true); status_->setAlignment(Qt::AlignCenter); layout->addWidget(status_);
  status_->setObjectName("referencePreviewStatus");
  transport_ = new QWidget(this); transport_->setObjectName("referencePreviewTransport"); auto* controls = new QHBoxLayout(transport_); controls->setContentsMargins(3, 0, 3, 0); controls->setSpacing(6);
  play_ = new QToolButton; play_->setObjectName("referencePreviewPlay"); play_->setAccessibleName("Play or pause preview"); play_->setText("▶"); controls->addWidget(play_);
  scrub_ = new QSlider(Qt::Horizontal); scrub_->setObjectName("referencePreviewSeek"); scrub_->setRange(0, 10000); scrub_->setAccessibleName("Preview position"); controls->addWidget(scrub_, 1);
  time_ = new QLabel; controls->addWidget(time_);
  mute_ = new QToolButton; mute_->setText("♪"); mute_->setCheckable(true); mute_->setAccessibleName("Mute preview"); mute_->setToolTip("Mute preview"); controls->addWidget(mute_);
  layout->addWidget(transport_); transport_->hide();
  close_ = new QToolButton(this); close_->setObjectName("referencePreviewClose"); close_->setText("×"); close_->setFixedSize(26, 26);
  close_->setStyleSheet("QToolButton{background:#353943;color:#f0f2f7;border:1px solid #545966;border-radius:13px;font-size:20px;padding:0;}QToolButton:hover{background:#555c69;}");
  close_->setAccessibleName("Close preview"); close_->setToolTip("Close preview (Esc)");
  connect(close_, &QToolButton::clicked, this, &QWidget::close);
  connect(play_, &QToolButton::clicked, this, [this] { set_playing(!playing_); });
  connect(scrub_, &QSlider::valueChanged, this, [this](int value) { if (data_) seek(data_->duration * value / 10000); });
  connect(mute_, &QToolButton::toggled, this, [this](bool value) { muted_ = value; mute_->setText(value ? "♪̸" : "♪"); output_.stop(); sync_audio(); });
  pool_.setMaxThreadCount(1); timer_.setTimerType(Qt::PreciseTimer); timer_.setInterval(33);
  connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
}
ReferencePreview::~ReferencePreview() { cancel(); pool_.waitForDone(); }
void ReferencePreview::place(QPoint anchor) {
  const auto* screen = QGuiApplication::screenAt(anchor);
  if (!screen) screen = QGuiApplication::primaryScreen();
  if (screen) {
    const auto bounds = screen->availableGeometry();
    anchor.setX(std::clamp(anchor.x(), bounds.left(), std::max(bounds.left(), bounds.right() - width())));
    anchor.setY(std::clamp(anchor.y(), bounds.top(), std::max(bounds.top(), bounds.bottom() - height())));
  }
  move(anchor); show(); raise(); activateWindow(); setFocus();
}
void ReferencePreview::openWidget(QWidget* content, const QString& name, QPoint anchor, QSize size) {
  cancel();
  canvas_->hide(); waveform_->hide(); transport_->hide(); status_->hide();
  if (content_ && content_ != content) content_->hide();
  if (content && content_ != content) {
    content_ = content;
    static_cast<QVBoxLayout*>(layout())->insertWidget(0, content, 1);
  }
  if (content_) content_->show();
  setToolTip(name);
  resize(size);
  place(anchor);
}
void ReferencePreview::cancel() {
  ++generation_; stop_.request_stop(); pool_.clear(); timer_.stop(); playing_ = false; frame_pending_ = false;
  output_.stop(); data_.reset(); canvas_->image = {}; canvas_->scene.reset();
  waveform_->refresh({}, {}, 0); waveform_->setPreviewView({}, {});
}
void ReferencePreview::open(ReferencePreviewInput input, QPoint anchor) {
  const auto name = QString::fromStdString(input.reference.name);
  const bool audio_only = input.reference.kind == core::ReferenceKind::audio;
  open([input = std::move(input)](std::stop_token stop) { return load_reference_preview(input, false, stop); }, name, anchor, audio_only);
}
void ReferencePreview::open(Loader loader, const QString& name, QPoint anchor, bool audio_only) {
  cancel(); stop_ = std::stop_source{}; const auto stop = stop_.get_token(); const auto generation = generation_;
  position_ = 0; rendered_ = -1; audio_failed_ = false; muted_ = false; mute_->setChecked(false);
  if (content_) content_->hide();
  canvas_->fit(); canvas_->show(); waveform_->hide(); transport_->hide(); status_->setText("Loading preview…"); status_->show();
  setToolTip(name);
  resize(360, audio_only ? 158 : 252);
  place(anchor);
  pool_.start([this, loader = std::move(loader), stop, generation] {
    std::shared_ptr<ReferencePreviewData> data; QString error;
    try { if (!stop.stop_requested()) data = std::make_shared<ReferencePreviewData>(loader(stop)); }
    catch (const std::exception& exception) { error = QString::fromUtf8(exception.what()); }
    QMetaObject::invokeMethod(this, [this, data, error, stop, generation] {
      if (!stop.stop_requested() && generation == generation_ && isVisible()) ready(data, error);
    }, Qt::QueuedConnection);
  });
}
void ReferencePreview::ready(std::shared_ptr<ReferencePreviewData> data, const QString& error) {
  if (!error.isEmpty() || !data) { status_->setText(error.isEmpty() ? "Preview unavailable" : error); return; }
  data_ = std::move(data); canvas_->image = data_->poster; canvas_->scene = data_->scene; canvas_->update();
  canvas_->setToolTip(data_->scene ? "Drag to orbit · Shift-drag to pan · Wheel to zoom · Double-click to fit" : "Drag to pan · Wheel to zoom · Double-click to fit");
  const bool audio_only = data_->kind == core::ReferenceKind::audio;
  waveform_->setVisible(audio_only); canvas_->setVisible(!audio_only);
  if (audio_only) waveform_->setPreviewView(data_->waveform, [this](double seconds) { seek(seconds); });
  transport_->setVisible(data_->duration > 0); mute_->setVisible(bool(data_->audio));
  status_->setText(data_->audio_error); status_->setVisible(!data_->audio_error.isEmpty());
  if (data_->duration > 0) { timer_.start(); set_playing(true); tick(); }
}
double ReferencePreview::position() const {
  if (!data_ || data_->duration <= 0) return 0;
  return std::min(position_ + (playing_ ? clock_.elapsed() / 1000.0 : 0), data_->duration);
}
void ReferencePreview::set_playing(bool playing) {
  if (!data_ || data_->duration <= 0) return;
  position_ = position();
  if (playing && position_ >= data_->duration) { position_ = 0; ++seek_generation_; rendered_ = -1; }
  clock_.restart(); playing_ = playing; play_->setText(playing_ ? "Ⅱ" : "▶");
  if (!playing_) output_.stop(); else sync_audio();
}
void ReferencePreview::seek(double seconds) {
  if (!data_ || data_->duration <= 0) return;
  position_ = std::clamp(seconds, 0.0, data_->duration); clock_.restart(); ++seek_generation_; rendered_ = -1;
  output_.stop(); sync_audio(); tick();
}
void ReferencePreview::sync_audio() {
  if (!data_ || !data_->audio || !playing_ || muted_ || audio_failed_) return;
  std::string error;
  if (!output_.start(error)) { audio_failed_ = true; status_->setText(QString::fromStdString(error)); status_->show(); return; }
  core::SoundAudioIntent intent; intent.trim_start = 0; intent.trim_end = data_->audio->duration; intent.loop = false;
  output_.follow(data_->audio, intent, position(), true);
}
void ReferencePreview::tick() {
  if (!data_ || !isVisible()) return;
  const auto seconds = position();
  if (playing_ && seconds >= data_->duration) set_playing(false);
  sync_audio();
  { const QSignalBlocker blocker(scrub_); if (!scrub_->isSliderDown()) scrub_->setValue(int(seconds / data_->duration * 10000)); }
  time_->setText(clock_text(seconds) + " / " + clock_text(data_->duration));
  if (data_->kind == core::ReferenceKind::audio) waveform_->refresh(data_->audio, {}, seconds);
  const bool reached_end = seconds >= data_->duration;
  if ((!data_->reader && !data_->video) || frame_pending_ ||
      (reached_end ? rendered_ >= data_->duration : std::floor(seconds * 30) == std::floor(rendered_ * 30))) return;
  frame_pending_ = true; const auto data = data_; const auto generation = generation_, seek_generation = seek_generation_; const auto stop = stop_.get_token();
  pool_.start([this, data, seconds, generation, seek_generation, stop] {
    QImage image; QString error;
    try { if (!stop.stop_requested()) {
      const auto frame = data->reader ? data->reader->frame(seconds) : data->video->frame(seconds, true);
      if (frame) image = reference_preview_pixels(*frame, 720);
    } } catch (const std::exception& exception) { error = QString::fromUtf8(exception.what()); }
    QMetaObject::invokeMethod(this, [this, image, error, seconds, generation, seek_generation, stop] {
      if (stop.stop_requested() || generation != generation_) return;
      frame_pending_ = false; if (seek_generation != seek_generation_) { tick(); return; }
      if (!image.isNull()) { canvas_->image = image; canvas_->update(); rendered_ = seconds; }
      if (!error.isEmpty()) { set_playing(false); status_->setText(error); status_->show(); return; }
      // Catch up without an extra timer interval; a late frame must not hide the tail.
      if (!image.isNull()) tick();
    }, Qt::QueuedConnection);
  });
}
void ReferencePreview::closeEvent(QCloseEvent* event) { cancel(); event->accept(); }
void ReferencePreview::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { close(); event->accept(); }
  else if (event->key() == Qt::Key_Space) { set_playing(!playing_); event->accept(); }
  else if (event->key() == Qt::Key_F) { canvas_->fit(); event->accept(); }
  else QWidget::keyPressEvent(event);
}
void ReferencePreview::resizeEvent(QResizeEvent* event) { QWidget::resizeEvent(event); close_->move(width()-34, 8); close_->raise(); }
}
