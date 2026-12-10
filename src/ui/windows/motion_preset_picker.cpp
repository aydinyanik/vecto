#include "motion_preset_picker.hpp"
#include "attribute_help.hpp"
#include "ui_theme_colors.hpp"

namespace vecto::ui::windows {

MotionPresetTile::MotionPresetTile(core::MotionFamily family, core::MotionDirection direction, QWidget* parent)
  : QAbstractButton(parent) {
  procedure.family = family; procedure.direction = direction;
  setObjectName(QStringLiteral("motionPreset_") + QString::fromUtf8(core::motion_family_name(family).data()) +
      QStringLiteral("_") + QString::fromUtf8(core::motion_direction_name(direction).data()));
  setText(motionVariantLabel(procedure));
  setAccessibleName(motionPresetLabel(family) + QStringLiteral(": ") + text());
  bind_attribute_help(this, QStringLiteral("timeline.motion_preset.") +
      QString::fromUtf8(core::motion_family_name(family).data()) + QStringLiteral(".") +
      QString::fromUtf8(core::motion_direction_name(direction).data()));
  setCheckable(true); setFocusPolicy(Qt::StrongFocus); setFixedSize(99, 75);
}

void MotionPresetTile::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
  if (!isEnabled()) p.setOpacity(.45);
  p.setPen(Qt::NoPen);
  p.setBrush(theme_color(isChecked() ? QColor("#634126") : hasFocus() || underMouse() ? QColor("#414141") : QColor("#292929"), this));
  p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), ui_corner_radius(5, this), ui_corner_radius(5, this));
  const QRectF r = QRectF(rect()).adjusted(9, 7, -9, -7);
  const bool crossing = core::elastic_return_crossing(procedure);
  const double duration = crossing ? 1 + procedure.tail : 1;
  const auto sample = [&](double t) {
    return t <= 1 ? core::sample_animation_procedure(procedure, t)
        : 1 + core::sample_animation_tail(procedure, t - 1, procedure.tail);
  };
  // Include custom amounts without clipping the selected profile's preview.
  double low = -.3, high = 1.6;
  for (int i = 0; i <= 128; ++i) {
    const double value = sample(duration * i / 128.0);
    low = std::min(low, value - .08); high = std::max(high, value + .08);
  }
  const auto point = [&](double t, double v) {
    return QPointF(r.left() + t / duration * r.width(), r.bottom() - (v - low) / (high - low) * r.height());
  };
  p.setPen(QPen(theme_color(QColor("#565656"), this), 1));
  p.drawLine(point(0, 0), point(duration, 0)); p.drawLine(point(0, 1), point(duration, 1));
  if (crossing) { p.setPen(QPen(theme_color(QColor("#827460"), this), 1, Qt::DashLine)); p.drawLine(point(1, low), point(1, high)); }
  QPainterPath path;
  for (int i = 0; i <= 128; ++i) {
    const double t = duration * i / 128.0;
    const auto pt = point(t, sample(t));
    if (i == 0) path.moveTo(pt); else path.lineTo(pt);
  }
  p.setPen(QPen(theme_color(QColor("#f0d5b7"), this), 1.7)); p.setBrush(Qt::NoBrush); p.drawPath(path);
  p.setPen(Qt::NoPen); p.setBrush(theme_color(QColor("#f0d5b7"), this));
  for (const auto pt : {point(0, 0), point(1, 1)})
    p.drawPolygon(QPolygonF{pt + QPointF(0, -3), pt + QPointF(3, 0), pt + QPointF(0, 3), pt + QPointF(-3, 0)});
}

MotionPresetPicker::MotionPresetPicker(std::function<void(core::AnimationProcedure)> apply, QWidget* parent, bool embedded)
  : QWidget(parent, embedded ? Qt::Widget : Qt::Popup), embedded_(embedded), apply_(std::move(apply)) {
  setObjectName(QStringLiteral("motionPresetPicker"));
  setAccessibleName(QStringLiteral("Built-in motion presets")); setStyleSheet(product_theme());
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(10, 10, 10, 10); layout->setSpacing(8);
  target_label_ = new QLabel(this); target_label_->setObjectName(QStringLiteral("motionPresetTarget"));
  layout->addWidget(target_label_);
  current_label_ = new QLabel(this); current_label_->setObjectName(QStringLiteral("motionPresetCurrent"));
  current_label_->setWordWrap(embedded_);
  layout->addWidget(current_label_);
  if (embedded_) { target_label_->hide(); current_label_->hide(); }
  scroll_ = new QScrollArea(this); scroll_->setWidgetResizable(true); scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setObjectName(QStringLiteral("motionPresetScroll"));
  auto* content = new QWidget(scroll_); auto* sections = new QVBoxLayout(content);
  sections->setContentsMargins(0, 0, 0, 0); sections->setSpacing(10);
  group_ = new QButtonGroup(this);
  gallery_ = new QGridLayout; gallery_->setSpacing(10);
  sections->addLayout(gallery_);
  columns_ = embedded_ ? 1 : 2;
  const auto section = [&](const auto& families, bool symmetric = false) {
    for (const auto family : families) {
      auto* pair = new QWidget(content); auto* column = new QVBoxLayout(pair);
      pair->setObjectName(QStringLiteral("motionFamily_") + QString::fromUtf8(core::motion_family_name(family).data()) +
          (symmetric ? QStringLiteral("_symmetric") : QString{}));
      column->setContentsMargins(0, 0, 0, 0); column->setSpacing(4);
      column->addWidget(new QLabel(motionPresetLabel(family), pair));
      auto* row = new QHBoxLayout; row->setSpacing(4);
      const auto directions = symmetric
          ? std::array{core::MotionDirection::in_out, core::MotionDirection::out_in}
          : std::array{core::MotionDirection::in, core::MotionDirection::out};
      for (const auto direction : directions) {
        auto* tile = new MotionPresetTile(family, direction, pair);
        tiles_.push_back(tile); group_->addButton(tile); row->addWidget(tile);
        connect(tile, &QAbstractButton::clicked, this, [this, tile] {
          pending_ = core::AnimationProcedure{};
          pending_.family = tile->procedure.family; pending_.direction = tile->procedure.direction;
          tile->procedure = pending_; tile->update();
          has_selection_ = true;
          apply_button_->setEnabled(selection_available_); update_current(); start_audition();
        });
      }
      if (embedded_) row->addStretch();
      column->addLayout(row);
      const int index = static_cast<int>(pairs_.size()); pairs_.push_back(pair);
      gallery_->addWidget(pair, index / columns_, index % columns_);
    }
  };
  section(std::array{core::MotionFamily::smooth}, true);
  section(motionCharacterFamilies);
  section(motionEasingFamilies);
  sections->addStretch(); scroll_->setWidget(content); layout->addWidget(scroll_, 1);
  actions_ = new QHBoxLayout; actions_->setSpacing(6);
  live_preview_ = new QCheckBox(QStringLiteral("Live Preview"), this);
  live_preview_->setObjectName(QStringLiteral("motionLivePreview"));
  live_preview_->setAccessibleName(QStringLiteral("Loop motion preview without editing the document"));
  live_preview_->setToolTip(QStringLiteral("Audition clicked thumbnails in the scene and graph. Cancel restores the original frame and playback."));
  live_preview_->setChecked(QSettings{}.value(QStringLiteral("animation/motionLivePreview"), true).toBool());

  auto* cancel = new QPushButton(QStringLiteral("Cancel"), this);
  cancel->setObjectName(QStringLiteral("motionPresetCancel"));
  apply_button_ = new QPushButton(QStringLiteral("Accept"), this);
  apply_button_->setObjectName(QStringLiteral("motionPresetApply"));
  apply_button_->setEnabled(false);
  actions_->addWidget(apply_button_); actions_->addWidget(cancel);
  actions_->addWidget(live_preview_); actions_->addStretch(); layout->addLayout(actions_);
  scroll_->viewport()->installEventFilter(this);
  connect(cancel, &QPushButton::clicked, this, [this] { cancel_draft(); });
  connect(apply_button_, &QPushButton::clicked, this, [this] {
    if (!has_selection_ || !selection_available_) return;
    if (embedded_) stop_audition(); else hide();
    apply_(pending_);
  });
  connect(live_preview_, &QCheckBox::toggled, this, [this](bool enabled) {
    QSettings{}.setValue(QStringLiteral("animation/motionLivePreview"), enabled);
    if (enabled) start_audition(); else stop_audition();
  });
  timer_.setTimerType(Qt::PreciseTimer); timer_.setInterval(16);
  connect(&timer_, &QTimer::timeout, this, [this] {
    if (!tick_ || !tick_(clock_.nsecsElapsed() / 1e9)) timer_.stop();
  });
  if (!embedded_) resize(462, 560);
}

MotionPresetPicker::~MotionPresetPicker() { stop_audition(); }

void MotionPresetPicker::setAuditionCallbacks(std::function<bool(std::optional<core::AnimationProcedure>)> begin,
    std::function<bool(double)> tick, std::function<void()> end) {
  begin_ = std::move(begin); tick_ = std::move(tick); end_ = std::move(end);
}

QHBoxLayout* MotionPresetPicker::footerLayout() const { return actions_; }

bool MotionPresetPicker::selectionAvailable() const { return selection_available_; }

void MotionPresetPicker::setSelectionAvailable(bool available) {
  selection_available_ = available; scroll_->setEnabled(available);
  apply_button_->setEnabled(available && has_selection_);
  if (!available) stop_audition();
}

void MotionPresetPicker::pauseAudition() { stop_audition(); }

void MotionPresetPicker::clearSelection() {
  has_selection_ = false;
  stop_audition();
  group_->setExclusive(false);
  for (auto* tile : tiles_) { tile->setChecked(false); tile->clearFocus(); }
  group_->setExclusive(true);
  apply_button_->setEnabled(false); update_current();
}

void MotionPresetPicker::detachAudition() {
  timer_.stop(); audition_started_ = false; begin_ = {}; tick_ = {}; end_ = {};
}

void MotionPresetPicker::setSelection(std::optional<core::AnimationProcedure> procedure, const QString& target,
                  core::MotionDirection /*default_direction*/, bool audition) {
  // The docked gallery is an explicit choice, independent of the keys' current profile.
  if (embedded_) { target_label_->setText(target); clearSelection(); return; }
  has_selection_ = true;
  pending_ = procedure.value_or(core::AnimationProcedure{});
  // The visible Slow/Slow default is a draft, never an implicit document edit.
  target_label_->setText(target); update_current();
  apply_button_->setEnabled(selection_available_);
  group_->setExclusive(false);
  MotionPresetTile* selected{};
  for (auto* tile : tiles_) {
    const auto family = tile->procedure.family; const auto direction = tile->procedure.direction;
    tile->procedure = core::AnimationProcedure{};
    tile->procedure.family = family; tile->procedure.direction = direction;
    const bool match = family == pending_.family && direction == pending_.direction;
    // Show exact authored parameters on the matching card; browsing is not reset.
    if (match) { tile->procedure = pending_; selected = tile; }
    tile->setChecked(match); tile->update();
  }
  group_->setExclusive(true);
  if (selected) { scroll_->ensureWidgetVisible(selected); selected->setFocus(Qt::OtherFocusReason); }
  else if (!tiles_.empty()) { scroll_->ensureWidgetVisible(tiles_.front()); tiles_.front()->setFocus(Qt::OtherFocusReason); }
  if (!audition) stop_audition(); else if (isVisible()) start_audition();
}

bool MotionPresetPicker::eventFilter(QObject* watched, QEvent* event) {
  if (watched == scroll_->viewport() && event->type() == QEvent::Resize && !reflow_queued_) {
    reflow_queued_ = true;
    QTimer::singleShot(0, this, [this] { reflow_queued_ = false; reflow(); });
  }
  return QWidget::eventFilter(watched, event);
}

void MotionPresetPicker::showEvent(QShowEvent* event) { QWidget::showEvent(event); if (!embedded_) start_audition(); }

void MotionPresetPicker::hideEvent(QHideEvent* event) { stop_audition(); QWidget::hideEvent(event); }

void MotionPresetPicker::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { cancel_draft(); return; }
  QWidget::keyPressEvent(event);
}

void MotionPresetPicker::reflow() {
  const int columns = embedded_ ? std::max(1, (scroll_->viewport()->width() + 10) / 212) : 2;
  if (columns == columns_) return;
  columns_ = columns;
  while (auto* item = gallery_->takeAt(0)) delete item;
  for (int i = 0; i < static_cast<int>(pairs_.size()); ++i) gallery_->addWidget(pairs_[i], i / columns_, i % columns_);
}

void MotionPresetPicker::cancel_draft() {
  if (!embedded_) { hide(); return; }
  clearSelection(); if (discardDraft) discardDraft();
}

void MotionPresetPicker::start_audition() {
  if (!has_selection_ || !isVisible() || !isEnabled() || !selection_available_ || !live_preview_->isChecked() || !begin_) return;
  if (!begin_(has_selection_ ? std::optional{pending_} : std::nullopt)) { stop_audition(); return; }
  audition_started_ = true; update_current(); clock_.restart(); timer_.start();
}

void MotionPresetPicker::stop_audition() {
  timer_.stop();
  if (audition_started_) { audition_started_ = false; if (end_) end_(); update_current(); }
}

void MotionPresetPicker::update_current() {
  if (!has_selection_) { current_label_->setText(QStringLiteral("Choose a motion")); return; }
  current_label_->setText(motionPresetLabel(pending_.family) + QStringLiteral(" · ") + motionVariantLabel(pending_) +
      (embedded_ && live_preview_->isChecked() && !audition_started_ ? QStringLiteral(" · Preview paused") : QString{}));
  current_label_->setToolTip(QStringLiteral("Existing profiles retain their parameters until another thumbnail is chosen. Adjust motion in the graph."));
}

}  // namespace vecto::ui::windows
