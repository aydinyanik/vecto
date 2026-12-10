#pragma once

#include "ui_icons.hpp"
#include "keyframe_notice_policy.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/swatch.hpp"
#include <QtCore/QPropertyAnimation>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>
#include <algorithm>
#include <functional>
#include <optional>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vecto::ui::windows {

// A small owned layered window: translucent children cannot composite through
// the paintless Ganesh/DComp canvas. Animating windowOpacity does no scene work.
class CanvasScaleNotice final : public QWidget {
 public:
  CanvasScaleNotice(QWidget* canvas, std::function<void()> switch_to_shape,
                    std::function<void()> disable_auto_key,
                    std::function<void()> keyframes_undone);

  void sync(bool auto_key, bool transform_context);

  void sync_keyframes(core::EditorServices& editor);
  // One reminder per isolation session; dismissing it leaves isolation active.
  void sync_isolation(core::EditorServices& editor, std::function<void()> changed,
                      std::function<void(const QString&)> failed);

  // A blue question with an accept and a decline button, like the isolation reminder:
  // it stays until answered or withdrawn. `key` names who asked, so a later question
  // replaces it and only its asker withdraws it. `accept`/`decline` run on the buttons.
  struct Question final {
    QString key;
    QString message;
    QString icon;
    QString accessible_name;
    QString accept_text;
    QString decline_text;
    QString accept_help;
    QString decline_help;
    std::function<void()> accept;
    std::function<void()> decline;
  };
  void ask(Question question);
  void withdraw(const QString& key);

  // Snapshot and Not Now; `take` runs on Snapshot.
  void ask_liquify_snapshot(std::function<void()> take);
  void withdraw_liquify_snapshot();

  void resized_transform();

  void warn_shape_resize(const QString& message);

  // Blue helper message (not an error), e.g. a swatch link that was paused.
  void inform_link_paused(const QString& message);
  // Polls `preparing` while the canvas is visible; while it is true a blue message says the
  // one-time 3D particle setup is running (first use after installing or updating Vecto).
  void watch_particle_preparation(std::function<bool()> preparing);
  // Red memory warning (playback cache, 3D rendering) with Switch to Full Frames
  // and Trim Preview Range actions when offered; it stays while hovered.
  void set_memory_actions(std::function<void()> full_frames, std::function<void()> trim);
  void warn_memory_full(const QString& message, bool offer_full_frames, bool offer_trim);
  // Shows the helper when a committed edit pauses a swatch link that was active
  // (a Fill/Stroke mode switch). Previews, loads and undone deletions do not.
  void sync_links(core::EditorServices& editor);

 protected:
  void paintEvent(QPaintEvent*) override;
  bool eventFilter(QObject*, QEvent* event) override;

 private:
  void dismiss_keyframes();
  bool standing_notice() const;
  void restore_reminder();
  void update_content();
  bool animate_enabled() const;
  void animate(bool appearing);
  void position();
  QWidget* canvas_;
  QLabel* label_{};
  QLabel* icon_{};
  QList<QPushButton*> transform_buttons_;
  QPushButton* disable_button_{};
  QPushButton* undo_button_{};
  QPushButton *disable_isolation_button_{}, *dismiss_isolation_button_{};
  QPushButton *accept_question_button_{}, *decline_question_button_{};
  QPushButton* full_frames_button_{};
  QPushButton* trim_button_{};
  QBoxLayout* row_{};
  std::function<void()> switch_to_shape_;
  std::function<void()> disable_auto_key_;
  std::function<void()> disable_isolation_;
  std::optional<Question> question_;
  std::function<void()> keyframes_undone_;
  std::function<void()> full_frames_, trim_;
  core::EditorServices* editor_{};
  KeyframeNoticePolicy keyframe_policy_;
  std::uint64_t keyframe_revision_{};
  QPropertyAnimation fade_;
  QTimer reminder_timer_;
  QTimer isolation_timer_;
  QTimer keyframe_timer_;
  QTimer warning_timer_;
  QTimer preparation_timer_;
  std::function<bool()> particle_preparing_;
  QString warning_message_;
  QString helper_icon_, helper_name_; // Of the blue helper message shown.
  std::vector<core::InactiveSwatchLink> active_links_;  // Active links of the last committed state.
  std::uint64_t links_generation_{};
  bool warning_active_{};
  bool helper_message_{};
  bool preparation_shown_{};
  bool memory_full_{}, offer_full_frames_{}, offer_trim_{};
  bool red_content_{};
  bool reminder_{};
  bool isolation_active_{}, isolation_reminder_{};
  bool auto_key_{};
  bool context_{};
  bool requested_{};
  bool acknowledged_{};
};

}  // namespace vecto::ui::windows
