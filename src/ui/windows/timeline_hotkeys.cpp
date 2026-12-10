#include "timeline_hotkeys.hpp"
#include "timeline_panel.hpp"
#include "curve_presets.hpp"
#include "hotkey_preferences.hpp"
#include "hotkey_context_menu.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/motion_commands.hpp"
#include <QtGui/QAction>
#include <QtGui/QWindow>
#include <cmath>

namespace vecto::ui::windows {
namespace {
constexpr const char* commands[]{
    "timelinePreviousKey", "timelineNextKey", "timelinePreviousFrame", "timelineNextFrame",
    "timelineBackTen", "timelineForwardTen", "timelineAutoKey", "timelineStart", "timelineEnd",
    "timelineRangeStart", "timelineRangeEnd", "timelineAnimatedOnly", "timelineAllObjects",
    "timelineEasyEase", "timelineEaseIn", "timelineEaseOut", "timelineToggleCurves"};
}

TimelineHotkeys::TimelineHotkeys(TimelinePanel& panel) : QObject(&panel), panel_(panel) {
  auto* menu = new QMenu(QStringLiteral("Animation Shortcuts"), &panel);
  menu->setObjectName(QStringLiteral("TimelineShortcutMenu"));
  menu->setToolTipsVisible(true);
  panel.keys_->addAction(menu->menuAction());
  for (const auto* name : commands) {
    const auto id = QString::fromLatin1(name);
    const auto entry = hotkeys().commands().value(id);
    auto* action = menu->addAction(entry.title);
    action->setObjectName(id);
    // Event routing below owns scope and typing protection, not QAction dispatch.
    action->setProperty("hotkeyBound", true);
    action->setProperty("hotkeyId", id);
    connect(action, &QAction::triggered, this, [this, id] { invoke(id); });
    hotkeys().observe(action, [action, id, entry] {
      const auto shortcut = hotkeys().binding(id).text();
      action->setText(entry.title + '\t' + shortcut);
      action->setToolTip(attribute_tooltip(id) + QStringLiteral(" · ") + shortcut);
      action->setProperty("commandSearchShortcut", shortcut);
    });
  }
  const std::pair<QPushButton*, const char*> buttons[]{
      {panel.rewind_, "timelineStart"}, {panel.fast_forward_, "timelineEnd"},
      {panel.previous_key_, "timelinePreviousKey"}, {panel.next_key_, "timelineNextKey"},
      {panel.previous_, "timelinePreviousFrame"}, {panel.next_, "timelineNextFrame"},
      {panel.auto_key_, "timelineAutoKey"}};
  for (const auto& [button, name] : buttons) {
    const auto id = QString::fromLatin1(name);
    button->setObjectName(id);
    bind_attribute_help(button, id);
    install_hotkey_context(button, [id] { return id; });
    hotkeys().observe(button, [button, id] {
      button->setToolTip(attribute_tooltip(id) + QStringLiteral(" · ") + hotkeys().binding(id).text());
    });
  }
  qApp->installEventFilter(this);
}

bool TimelineHotkeys::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
  auto* focus = QApplication::focusWidget();
  if (!focus || (focus->window() != panel_.window() && !panel_.ownsEditorWidget(focus)) || hotkey_editor_owns_keyboard() ||
      QApplication::activePopupWidget() || QApplication::activeModalWidget() || QWidget::keyboardGrabber() ||
      DrawingFlip::typing(focus) || panel_.editor_.session.text_edit()) return false;
  if (watched != focus && watched != focus->window()->windowHandle()) return false;
  const bool timeline = panel_.ownsEditorWidget(focus);
  auto* key = static_cast<QKeyEvent*>(event);
  for (const auto* name : commands) {
    const auto id = QString::fromLatin1(name);
    if (hotkeys().commands().value(id).scope == HotkeyScope::timeline && !timeline) continue;
    if (!hotkeys().matches(id, *key)) continue;
    event->accept();
    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) invoke(id);
    return true;
  }
  return false;
}

void TimelineHotkeys::invoke(const QString& id) {
  auto& p = panel_;
  auto& timeline = p.editor_.timeline;
  if (id == "timelinePreviousKey" || id == "timelineNextKey") {
    const auto direction = id == "timelinePreviousKey" ? -1 : 1;
    const auto& selected = timeline.timeline_selection().tracks;
    if (selected.empty()) { p.frame_command(timeline.step_to_key(direction)); return; }
    std::optional<double> destination;
    for (const auto& track_id : selected) {
      const auto* track = p.editor_.session.document().find_container_animation_track(track_id);
      if (!track) continue;
      for (const auto& key : track->keys) {
        if (direction < 0 ? key.frame >= timeline.current_frame() : key.frame <= timeline.current_frame()) continue;
        if (!destination || (direction < 0 ? key.frame > *destination : key.frame < *destination)) destination = key.frame;
      }
    }
    if (destination) {
      const auto frame = static_cast<std::int32_t>(direction < 0 ? std::floor(*destination) : std::ceil(*destination));
      p.frame_command(timeline.set_current_frame(std::clamp(frame,
          timeline.active_timeline().playback_start, timeline.active_timeline().playback_end)));
    }
  } else if (id == "timelinePreviousFrame" || id == "timelineNextFrame" ||
             id == "timelineBackTen" || id == "timelineForwardTen") {
    const auto delta = id == "timelinePreviousFrame" ? -1 : id == "timelineNextFrame" ? 1 :
        id == "timelineBackTen" ? -10 : 10;
    p.frame_command(timeline.step_frame(delta));
  } else if (id == "timelineStart" || id == "timelineEnd") {
    p.scrub_to_frame(id == "timelineStart" ? timeline.active_timeline().playback_start : timeline.active_timeline().playback_end);
  } else if (id == "timelineAutoKey") {
    p.command(timeline.set_auto_key(!timeline.auto_key()));
  } else if (id == "timelineRangeStart" || id == "timelineRangeEnd") {
    const auto range = timeline.active_timeline();
    const auto frame = timeline.current_frame();
    p.command(timeline.edit_timeline(range.fps,
        id == "timelineRangeStart" ? frame : std::min(range.playback_start, frame),
        id == "timelineRangeEnd" ? frame : std::max(range.playback_end, frame)));
  } else if (id == "timelineAnimatedOnly" || id == "timelineAllObjects") {
    p.filter_->setCurrentIndex(0);
    p.content_filter_->setCurrentIndex(id == "timelineAnimatedOnly" ? 1 : 0);
  } else if (id == "timelineToggleCurves") {
    p.mode_->setCurrentIndex(p.mode_->currentIndex() == 1 ? 0 : 1);
  } else if (id == "timelineEasyEase" || id == "timelineEaseIn" || id == "timelineEaseOut") {
    const auto direction = id == "timelineEaseIn" ? core::MotionDirection::in :
        id == "timelineEaseOut" ? core::MotionDirection::out : core::MotionDirection::in_out;
    for (const auto& preset : curve_presets()) {
      if (preset.procedure && preset.procedure->family == core::MotionFamily::strong &&
          preset.procedure->direction == direction) {
        p.command(p.editor_.motion.set_selected_curve_preset(preset.procedure));
        break;
      }
    }
  }
}
}  // namespace vecto::ui::windows
