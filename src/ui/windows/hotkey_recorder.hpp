#pragma once
#include "hotkey_preferences.hpp"
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {

class HotkeyRecorder final : public QPushButton {
 public:
  explicit HotkeyRecorder(QWidget* parent);
  void set_binding(HotkeyBinding binding, bool gesture);
  void set_prompt(QString text, QString tooltip);
  void start_recording();
  std::function<void(int, Qt::KeyboardModifiers)> recorded;

 protected:
  bool event(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void keyReleaseEvent(QKeyEvent* event) override;
  void focusOutEvent(QFocusEvent* event) override;

 private:
  void stop_recording();
  HotkeyBinding binding_;
  QString prompt_, prompt_tooltip_;
  Qt::KeyboardModifiers pending_modifiers_{};
  bool gesture_{}, recording_{};
};

}  // namespace vecto::ui::windows
