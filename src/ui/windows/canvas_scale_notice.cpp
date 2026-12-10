#include "canvas_scale_notice.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "../system_cursor.hpp"
#include "attribute_help.hpp"
#include "ui_theme_colors.hpp"
#include <QtGui/QGuiApplication>

namespace vecto::ui::windows {

namespace {
// Wayland ignores global positions for top-level windows, so a Tool notice lands
// wherever the compositor places it. A tooltip-type window becomes an xdg_popup
// positioned relative to the canvas's window instead.
bool wayland_popup() {
  return QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
}

Qt::WindowFlags notice_window_flags() {
  return (wayland_popup() ? Qt::ToolTip : Qt::Tool) | Qt::FramelessWindowHint;
}

// Short, plain explanation of the first paused link and how to restore it.
QString link_paused_message(const core::Document& document, const std::vector<core::InactiveSwatchLink>& paused) {
  const auto& link = paused.front();
  const auto* swatch = document.swatches.find_swatch(link.swatch);
  const auto name = swatch ? QString::fromStdString(swatch->name) : QStringLiteral("swatch");
  const auto field = link.gradient ? std::optional{link.target} : core::gradient_apply_field(document, link.target);
  const auto ref = field ? core::parse_gradient_field_property(field->property) : std::nullopt;
  const bool stroke = ref && ref->path;
  auto message = link.gradient
      ? (stroke ? QStringLiteral("Stroke path gradient is off, so its link to '%1' is paused. Turn it back on to restore it.")
                : QStringLiteral("Fill is now Solid, so its link to '%1' is paused. Switch back to a gradient to restore it."))
      : (stroke ? QStringLiteral("Stroke now uses a path gradient, so its link to '%1' is paused. Turn it off to restore it.")
                : QStringLiteral("Fill now uses a gradient, so its link to '%1' is paused. Switch back to Solid to restore it."));
  message = message.arg(name);
  if (paused.size() > 1) message += QStringLiteral(" (%1 more links paused)").arg(paused.size() - 1);
  return message;
}
}  // namespace

CanvasScaleNotice::CanvasScaleNotice(QWidget* canvas, std::function<void()> switch_to_shape,
                  std::function<void()> disable_auto_key,
                  std::function<void()> keyframes_undone)
  : QWidget(canvas, notice_window_flags()), canvas_(canvas),
      switch_to_shape_(std::move(switch_to_shape)),
      disable_auto_key_(std::move(disable_auto_key)),
      keyframes_undone_(std::move(keyframes_undone)), fade_(this, "windowOpacity", this) {
  setObjectName(QStringLiteral("canvasTransformAutoKeyNotice"));
  setAccessibleName(QStringLiteral("Transform scale animation notice"));
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_ShowWithoutActivating);
  row_ = new QBoxLayout(QBoxLayout::LeftToRight, this);
  row_->setContentsMargins(14, 10, 14, 10);
  row_->setSpacing(10);
  auto* message = new QHBoxLayout;
  message->setSpacing(10);
  icon_ = new QLabel(this);
  auto* icon = icon_;
  icon->setStyleSheet(QStringLiteral("QLabel{background:transparent;}"));
  icon->setPixmap(ui_icon_pixmap(QStringLiteral("triangle-alert"), {20, 20},
                                "#ACCAE2", devicePixelRatioF()));
  icon->setFixedSize(20, 20);
  message->addWidget(icon);
  label_ = new QLabel(QStringLiteral(
      "Auto-key is animating transform scale, which can also scale strokes."), this);
  label_->setWordWrap(true);
  label_->setStyleSheet(QStringLiteral("QLabel{color:#D8E6F1;background:transparent;}"));
  message->addWidget(label_, 1);
  row_->addLayout(message, 1);
  auto* actions = new QHBoxLayout;
  actions->setSpacing(6);
  for (bool change : {true, false}) {
    auto* button = new QPushButton(change ? QStringLiteral("Switch to Shape")
                                         : QStringLiteral("Keep Transform"), this);
    button->setObjectName(change ? QStringLiteral("switchToShape") : QStringLiteral("keepTransform"));
    button->setAccessibleName(button->text());
    button->setCursor(system_cursor(Qt::PointingHandCursor));
    button->setStyleSheet(QStringLiteral(
        "QPushButton{color:#D8E6F1;background:#36516A;border:0;border-radius:5px;padding:7px 10px;}"
        "QPushButton:hover,QPushButton:focus{background:#46647F;}"
        "QPushButton:pressed{background:#2D4359;}"));
    actions->addWidget(button);
    transform_buttons_.push_back(button);
    connect(button, &QPushButton::clicked, this, [this, change] {
      acknowledged_ = true;
      requested_ = false;
      animate(false);
      if (change && switch_to_shape_) switch_to_shape_();
    });
  }
  disable_button_ = new QPushButton(QStringLiteral("Disable Auto-key"), this);
  disable_button_->setObjectName(QStringLiteral("disableAutoKey"));
  disable_button_->setAccessibleName(disable_button_->text());
  disable_button_->setCursor(system_cursor(Qt::PointingHandCursor));
  disable_button_->setStyleSheet(QStringLiteral(
      "QPushButton{color:#FFE4E4;background:#933D45;border:0;border-radius:5px;padding:7px 10px;}"
      "QPushButton:hover,QPushButton:focus{background:#B54A53;}"
      "QPushButton:pressed{background:#753039;}"));
  disable_button_->hide();
  actions->addWidget(disable_button_);
  connect(disable_button_, &QPushButton::clicked, this, [this] {
    if (disable_auto_key_) disable_auto_key_();
  });
  undo_button_ = new QPushButton(QStringLiteral("Undo"), this);
  undo_button_->setObjectName(QStringLiteral("undoAddedKeyframes"));
  undo_button_->setAccessibleName(QStringLiteral("Undo move and added keyframes"));
  undo_button_->setToolTip(QStringLiteral("Undo the move and the keyframes it added"));
  undo_button_->setCursor(system_cursor(Qt::PointingHandCursor));
  undo_button_->setStyleSheet(transform_buttons_.front()->styleSheet());
  undo_button_->hide();
  actions->addWidget(undo_button_);
  connect(undo_button_, &QPushButton::clicked, this, [this] {
    const auto revision = keyframe_revision_;
    dismiss_keyframes();
    if (editor_ && revision && editor_->timeline.undo_revision(revision).ok && keyframes_undone_)
      keyframes_undone_();
  });
  for (bool full_frames : {true, false}) {
    auto* button = new QPushButton(full_frames ? QStringLiteral("Switch to Full Frames")
                                               : QStringLiteral("Trim Preview Range"), this);
    button->setObjectName(full_frames ? QStringLiteral("playbackCacheFullFrames") : QStringLiteral("playbackCacheTrimPreview"));
    button->setAccessibleName(button->text());
    button->setToolTip(full_frames ? QStringLiteral("Cache one finished image per frame instead of every effect stage")
                                   : QStringLiteral("Trim the preview range to the frames cached in memory"));
    button->setCursor(system_cursor(Qt::PointingHandCursor));
    button->setStyleSheet(disable_button_->styleSheet());
    button->hide();
    actions->addWidget(button);
    (full_frames ? full_frames_button_ : trim_button_) = button;
    connect(button, &QPushButton::clicked, this, [this, full_frames] {
      warning_timer_.stop(); warning_active_ = false; memory_full_ = false;
      animate(false);
      if (const auto& action = full_frames ? full_frames_ : trim_; action) action();
    });
  }
  for (bool disable : {true, false}) {
    auto* button = new QPushButton(disable ? QStringLiteral("Turn off isolation mode")
                                          : QStringLiteral("Dismiss"), this);
    button->setObjectName(disable ? QStringLiteral("disableIsolation") : QStringLiteral("dismissIsolation"));
    button->setAccessibleName(button->text());
    button->setCursor(system_cursor(Qt::PointingHandCursor));
    button->setStyleSheet(transform_buttons_.front()->styleSheet());
    bind_attribute_help(button, disable ? QStringLiteral("view.isolation.turn_off")
                                        : QStringLiteral("view.isolation.dismiss"));
    button->hide();
    actions->addWidget(button);
    (disable ? disable_isolation_button_ : dismiss_isolation_button_) = button;
    connect(button, &QPushButton::clicked, this, [this, disable] {
      if (disable) { const auto action = disable_isolation_; if (action) action(); }
      else { isolation_reminder_ = false; restore_reminder(); }
    });
  }
  // Text, name and help are set by each question as it is asked.
  for (bool accept : {true, false}) {
    auto* button = new QPushButton(this);
    button->setCursor(system_cursor(Qt::PointingHandCursor));
    button->setStyleSheet(transform_buttons_.front()->styleSheet());
    button->hide();
    actions->addWidget(button);
    (accept ? accept_question_button_ : decline_question_button_) = button;
    connect(button, &QPushButton::clicked, this, [this, accept] {
      if (!question_) return;
      const auto action = accept ? question_->accept : question_->decline;
      const auto key = question_->key;
      withdraw(key);
      if (action) action();
    });
  }
  isolation_timer_.setParent(this);
  isolation_timer_.setObjectName(QStringLiteral("isolationReminderTimer"));
  isolation_timer_.setSingleShot(true);
  isolation_timer_.setTimerType(Qt::PreciseTimer);
  isolation_timer_.setInterval(30000);
  connect(&isolation_timer_, &QTimer::timeout, this, [this] {
    if (!isolation_active_) return;
    isolation_reminder_ = true;
    if (!warning_active_ && !keyframe_revision_) restore_reminder();
  });
  keyframe_timer_.setParent(this);
  keyframe_timer_.setObjectName(QStringLiteral("keyframeNoticeTimer"));
  keyframe_timer_.setSingleShot(true);
  keyframe_timer_.setInterval(8000);
  connect(&keyframe_timer_, &QTimer::timeout, this, [this] {
    if (underMouse() || undo_button_->hasFocus()) keyframe_timer_.start();
    else dismiss_keyframes();
  });
  warning_timer_.setParent(this);
  warning_timer_.setSingleShot(true);
  warning_timer_.setInterval(5000);
  connect(&warning_timer_, &QTimer::timeout, this, [this] {
    // A memory warning with actions stays while the pointer is on it.
    if (memory_full_ && underMouse()) { warning_timer_.start(); return; }
    warning_active_ = false; memory_full_ = false;
    restore_reminder();
  });
  row_->addLayout(actions);
  reminder_timer_.setParent(this);
  reminder_timer_.setObjectName(QStringLiteral("autoKeyReminderTimer"));
  reminder_timer_.setSingleShot(true);
  reminder_timer_.setTimerType(Qt::PreciseTimer);
  reminder_timer_.setInterval(30000);
  connect(&reminder_timer_, &QTimer::timeout, this, [this] {
    if (!auto_key_) return;
    reminder_ = true;
    if (warning_active_) return;
    update_content();
    position();
    if (canvas_->isVisible() && !canvas_->window()->isMinimized()) animate(true);
  });
  connect(&fade_, &QPropertyAnimation::finished, this, [this] {
    if (fade_.endValue().toReal() == 0.0) hide();
  });
  for (auto* host = canvas_; host; host = host->parentWidget())
    host->installEventFilter(this);
  // Compositors stack popups above every application, so a Wayland notice would
  // float over other apps after Alt+Tab. It hides while Vecto is inactive and
  // returns on activation if its message is still wanted; its timers keep running.
  if (wayland_popup()) {
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
      if (state != Qt::ApplicationActive) {
        fade_.stop();
        hide();
        return;
      }
      const bool wanted = warning_active_ || keyframe_revision_ || standing_notice();
      if (wanted && !isVisible() && canvas_->isVisible() && !canvas_->window()->isMinimized()) {
        update_content();
        position();
        animate(true);
      }
    });
  }
  hide();
}

void CanvasScaleNotice::sync(bool auto_key, bool transform_context) {
  if (auto_key && keyframe_revision_) dismiss_keyframes();
  if (auto_key && !auto_key_) reminder_timer_.start();
  if (!auto_key) {
    reminder_timer_.stop();
    reminder_ = false;
  }
  auto_key_ = auto_key;
  context_ = transform_context;
  if (!auto_key_) acknowledged_ = false;
  if (!warning_active_ && !keyframe_revision_ && !isolation_reminder_ && !question_ && (!auto_key_ || (!context_ && !reminder_))) {
    requested_ = false;
    if (isVisible() && fade_.endValue().toReal() != 0.0) animate(false);
  }
  // Keep the red reminder during the exit fade; reset content on the next show.
  if (auto_key_ && !isVisible()) update_content();
  position();
}

void CanvasScaleNotice::sync_isolation(core::EditorServices& editor, std::function<void()> changed,
                                      std::function<void(const QString&)> failed) {
  const bool active = editor.evaluation.canvas_isolation().active();
  disable_isolation_ = [&editor, changed = std::move(changed), failed = std::move(failed)] {
    const auto& scope = editor.evaluation.canvas_isolation();
    if (!scope.active()) return;
    const auto result = editor.evaluation.toggle_canvas_isolation(scope.mode);
    if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return; }
    if (changed) changed();
  };
  if (active == isolation_active_) return;
  isolation_active_ = active;
  if (active) isolation_timer_.start(30000);
  else {
    isolation_timer_.stop();
    const bool was_reminder = isolation_reminder_;
    isolation_reminder_ = false;
    if (was_reminder && !warning_active_ && !keyframe_revision_) restore_reminder();
  }
}

void CanvasScaleNotice::ask(Question question) {
  for (auto* button : {accept_question_button_, decline_question_button_}) {
    const bool accept = button == accept_question_button_;
    button->setText(accept ? question.accept_text : question.decline_text);
    button->setAccessibleName(button->text());
    button->setObjectName(question.key + (accept ? QStringLiteral("Accept") : QStringLiteral("Decline")));
    bind_attribute_help(button, accept ? question.accept_help : question.decline_help);
    // Hidden under the pointer by an earlier answer, they never saw it leave.
    button->setAttribute(Qt::WA_UnderMouse, false);
  }
  question_ = std::move(question);
  if (!warning_active_ && !keyframe_revision_) restore_reminder();
}

void CanvasScaleNotice::withdraw(const QString& key) {
  if (!question_ || question_->key != key) return;
  question_.reset();
  if (!warning_active_ && !keyframe_revision_) restore_reminder();
}

void CanvasScaleNotice::ask_liquify_snapshot(std::function<void()> take) {
  ask({QStringLiteral("liquifySnapshot"),
       QStringLiteral("Take a snapshot of this layer before Liquify? Reconstruct can then always return to it."),
       QStringLiteral("camera"), QStringLiteral("Liquify snapshot question"),
       QStringLiteral("Snapshot"), QStringLiteral("Not Now"),
       QStringLiteral("PaintLiquifySnapshotAccept"), QStringLiteral("PaintLiquifySnapshotDecline"),
       std::move(take), {}});
}

void CanvasScaleNotice::withdraw_liquify_snapshot() {
  withdraw(QStringLiteral("liquifySnapshot"));
}

bool CanvasScaleNotice::standing_notice() const {
  return reminder_ || isolation_reminder_ || question_ || (auto_key_ && requested_ && context_);
}

void CanvasScaleNotice::restore_reminder() {
  if (standing_notice()) {
    update_content();
    position();
    if (canvas_->isVisible() && !canvas_->window()->isMinimized()) animate(true);
  } else animate(false);
}

void CanvasScaleNotice::sync_keyframes(core::EditorServices& editor) {
  editor_ = &editor;
  if (keyframe_revision_ && (editor.timeline.auto_key() || !editor.timeline.can_undo_revision(keyframe_revision_)))
    dismiss_keyframes();
  const auto& event = editor.timeline.keyframe_commit_feedback();
  const bool available = !editor.timeline.auto_key() && event && editor.timeline.can_undo_revision(event->revision) &&
      canvas_->isVisible() && !canvas_->window()->isMinimized();
  if (!keyframe_policy_.consume(editor.session.document_session_generation(), event, available)) return;
  keyframe_revision_ = event->revision;
  warning_active_ = false;
  warning_timer_.stop();
  requested_ = false;
  reminder_ = false;
  undo_button_->setEnabled(true);
  update_content();
  position();
  animate(true);
  keyframe_timer_.start();
}

void CanvasScaleNotice::resized_transform() {
  if (!auto_key_ || !context_ || acknowledged_ || requested_ || reminder_ || isolation_reminder_ || question_ || warning_active_) return;
  requested_ = true;
  update_content();
  position();
  animate(true);
}

void CanvasScaleNotice::set_memory_actions(std::function<void()> full_frames, std::function<void()> trim) {
  full_frames_ = std::move(full_frames); trim_ = std::move(trim);
}
void CanvasScaleNotice::warn_memory_full(const QString& message, bool offer_full_frames, bool offer_trim) {
  if (!canvas_->isVisible() || canvas_->window()->isMinimized()) return;
  dismiss_keyframes();
  warning_message_ = message;
  warning_active_ = true;
  helper_message_ = false;
  memory_full_ = true; offer_full_frames_ = offer_full_frames; offer_trim_ = offer_trim;
  warning_timer_.setInterval(15000);  // Actions need longer than a plain warning.
  requested_ = false;
  update_content();
  position();
  animate(true);
  warning_timer_.start();
}
void CanvasScaleNotice::warn_shape_resize(const QString& message) {
  dismiss_keyframes();
  warning_message_ = message;
  warning_active_ = true;
  helper_message_ = false;
  memory_full_ = false;
  warning_timer_.setInterval(5000);
  requested_ = false;
  update_content();
  position();
  animate(true);
  warning_timer_.start();
}

void CanvasScaleNotice::inform_link_paused(const QString& message) {
  if (!canvas_->isVisible() || canvas_->window()->isMinimized()) return;
  dismiss_keyframes();
  warning_message_ = message;
  warning_active_ = true;
  helper_message_ = true;
  preparation_shown_ = false;
  helper_icon_ = QStringLiteral("unlink");
  helper_name_ = QStringLiteral("Swatch link paused");
  memory_full_ = false;
  warning_timer_.setInterval(8000);  // Longer than warnings: it explains how to restore.
  requested_ = false;
  update_content();
  position();
  animate(true);
  warning_timer_.start();
}

void CanvasScaleNotice::watch_particle_preparation(std::function<bool()> preparing) {
  particle_preparing_ = std::move(preparing);
  if (preparation_timer_.isActive()) return;
  preparation_timer_.setParent(this);
  preparation_timer_.setInterval(250);
  connect(&preparation_timer_, &QTimer::timeout, this, [this] {
    const bool preparing = particle_preparing_ && canvas_->isVisible() && particle_preparing_();
    // Shown again after a hidden canvas cleared it; another warning keeps its place.
    if (preparing && (!preparation_shown_ || !warning_active_)) {
      if (canvas_->window()->isMinimized()) return;
      dismiss_keyframes();
      warning_message_ = QStringLiteral("Preparing 3D particles for this computer. This happens once after installing or "
                                        "updating Vecto; particles appear in a few seconds.");
      warning_active_ = true; helper_message_ = true; memory_full_ = false; preparation_shown_ = true;
      helper_icon_ = QStringLiteral("hourglass");
      helper_name_ = QStringLiteral("Preparing 3D particles");
      warning_timer_.stop();  // Stays until the preparation ends.
      requested_ = false;
      update_content(); position(); animate(true);
    } else if (!preparing && preparation_shown_) {
      preparation_shown_ = false;
      if (warning_active_ && helper_message_) { warning_active_ = false; restore_reminder(); }
    }
  });
  preparation_timer_.start();
}

void CanvasScaleNotice::sync_links(core::EditorServices& editor) {
  if (editor.session.transaction_active()) return;  // Hover previews run in a transaction.
  const auto& document = editor.session.document();
  if (document.swatches.swatches().links.empty() && document.swatches.swatches().gradient_links.empty() && active_links_.empty()) {
    links_generation_ = editor.session.document_session_generation();
    return;
  }
  const auto inactive = core::inactive_swatch_links(document);
  std::vector<core::InactiveSwatchLink> active;
  const auto collect = [&](const core::AnimationPropertyAddress& target, const core::Uuid& swatch, bool gradient) {
    const core::InactiveSwatchLink link{target, swatch, gradient};
    if (std::ranges::find(inactive, link) == inactive.end()) active.push_back(link);
  };
  for (const auto& link : document.swatches.swatches().links) collect(link.target, link.swatch, false);
  for (const auto& link : document.swatches.swatches().gradient_links) collect(link.target, link.swatch, true);
  const bool same_session = links_generation_ == editor.session.document_session_generation();
  links_generation_ = editor.session.document_session_generation();
  std::vector<core::InactiveSwatchLink> paused;
  if (same_session)
    for (const auto& link : inactive)
      if (std::ranges::find(active_links_, link) != active_links_.end()) paused.push_back(link);
  active_links_ = std::move(active);
  if (!paused.empty()) inform_link_paused(link_paused_message(document, paused));
}

void CanvasScaleNotice::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(red_content_ ? QStringLiteral("#632B32")
                                     : QStringLiteral("#263C50")));
  painter.drawRoundedRect(QRectF(rect()), ui_corner_radius(9, this), ui_corner_radius(9, this));
}

bool CanvasScaleNotice::eventFilter(QObject*, QEvent* event) {
  if (event->type() == QEvent::Move || event->type() == QEvent::Resize)
    position();
  if (event->type() == QEvent::Hide || event->type() == QEvent::WindowStateChange) {
    if (!canvas_->isVisible() || canvas_->window()->isMinimized()) {
      dismiss_keyframes();
      warning_active_ = false;
      warning_timer_.stop();
      fade_.stop(); hide(); requested_ = false;
    }
  }
  if (event->type() == QEvent::Show || event->type() == QEvent::WindowStateChange) {
    if ((reminder_ || isolation_reminder_ || question_) && canvas_->isVisible() && !canvas_->window()->isMinimized() && !isVisible()) {
      update_content(); position(); animate(true);
    }
  }
  return false;
}

void CanvasScaleNotice::dismiss_keyframes() {
  if (!keyframe_revision_) return;
  keyframe_revision_ = 0;
  keyframe_timer_.stop();
  undo_button_->setEnabled(false);
  restore_reminder();
}

void CanvasScaleNotice::update_content() {
  const bool question = question_ && !warning_active_ && !keyframe_revision_;
  const bool isolation = isolation_reminder_ && !warning_active_ && !keyframe_revision_ && !question;
  red_content_ = (warning_active_ && !helper_message_) || (!warning_active_ && !keyframe_revision_ && !isolation && !question && reminder_);
  label_->setText(warning_active_ ? warning_message_ : keyframe_revision_ ? QStringLiteral("Keyframe(s) added.") : question ? question_->message : isolation ? QStringLiteral("You are in Isolation Mode, did you forget to turn it off?") : reminder_ ? QStringLiteral(
      "Auto key is enabled. Did you forget to turn it off?") : QStringLiteral(
      "Auto-key is animating transform scale, which can also scale strokes."));
  label_->setStyleSheet(red_content_ ? QStringLiteral("QLabel{color:#FFE4E4;background:transparent;}")
                                : QStringLiteral("QLabel{color:#D8E6F1;background:transparent;}"));
  icon_->setPixmap(ui_icon_pixmap(question ? question_->icon : isolation ? QStringLiteral("eye") : keyframe_revision_ ? QStringLiteral("check")
      : warning_active_ && helper_message_ ? helper_icon_ : QStringLiteral("triangle-alert"), {20, 20},
                                  red_content_ ? "#FFB4B4" : "#ACCAE2", devicePixelRatioF()));
  for (auto* button : transform_buttons_) button->setVisible(!warning_active_ && !reminder_ && !keyframe_revision_ && !isolation && !question);
  disable_button_->setVisible(reminder_ && !warning_active_ && !keyframe_revision_ && !isolation && !question);
  accept_question_button_->setVisible(question);
  decline_question_button_->setVisible(question);
  disable_isolation_button_->setVisible(isolation);
  dismiss_isolation_button_->setVisible(isolation);
  undo_button_->setVisible(keyframe_revision_ != 0);
  full_frames_button_->setVisible(warning_active_ && memory_full_ && offer_full_frames_);
  trim_button_->setVisible(warning_active_ && memory_full_ && offer_trim_);
  setAccessibleName(question ? question_->accessible_name : isolation ? QStringLiteral("Isolation Mode reminder") : warning_active_ && memory_full_ ? QStringLiteral("Memory full")
      : warning_active_ ? (helper_message_ ? helper_name_
                                                      : QStringLiteral("Shape resize unavailable")) : keyframe_revision_ ? QStringLiteral("Keyframes added") : reminder_ ? QStringLiteral("Auto key enabled warning")
                             : QStringLiteral("Transform scale animation notice"));
  update();
}

bool CanvasScaleNotice::animate_enabled() const {
#ifdef _WIN32
  BOOL enabled = TRUE;
  if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled)
    return false;
#endif
  return style()->styleHint(QStyle::SH_Widget_Animate, nullptr, this) != 0;
}

void CanvasScaleNotice::animate(bool appearing) {
  fade_.stop();
  if (appearing) {
    // A timer can ask while another application is active; activation shows it.
    if (wayland_popup() && QGuiApplication::applicationState() != Qt::ApplicationActive) {
      hide();
      return;
    }
    setWindowOpacity(0.0);
    show(); // WA_ShowWithoutActivating preserves canvas/gesture focus.
  }
  fade_.setStartValue(windowOpacity());
  fade_.setEndValue(appearing ? 1.0 : 0.0);
  fade_.setDuration(animate_enabled() ? (appearing ? 500 : 200) : 0);
  fade_.setEasingCurve(appearing ? QEasingCurve::OutCubic : QEasingCurve::InOutQuad);
  fade_.start();
}

void CanvasScaleNotice::position() {
  const int available = std::max(300, canvas_->width() - 24);
  row_->setDirection(QBoxLayout::LeftToRight);
  int natural_width = row_->sizeHint().width();
  // Helper messages size to one line of text (the wrapped label under-reports it).
  const bool helper = warning_active_ && helper_message_;
  if (helper) {
    const auto margins = row_->contentsMargins();
    natural_width = std::max(natural_width, label_->fontMetrics().horizontalAdvance(label_->text()) +
        icon_->width() + row_->spacing() + margins.left() + margins.right() + 8);
  }
  const int target_width = std::min({helper ? 1100 : 820, available, natural_width});
  row_->setDirection(target_width < natural_width && target_width < 560
      ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  setFixedWidth(target_width);
  layout()->activate();
  const int height = layout()->totalHeightForWidth(width());
  setFixedHeight(std::max(54, height > 0 ? height : sizeHint().height()));
  move(canvas_->mapToGlobal(QPoint((canvas_->width() - width()) / 2,
                                  canvas_->height() - this->height() - 16)));
}

}  // namespace vecto::ui::windows
