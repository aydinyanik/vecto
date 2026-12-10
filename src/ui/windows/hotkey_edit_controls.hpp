#pragma once
#include "hotkey_preferences.hpp"
#include <QtWidgets/QWidget>

class QBoxLayout;
class QComboBox;
class QPushButton;

namespace vecto::ui::windows {
class HotkeyRecorder;

// Shared compact assignment controls for Settings and command right-click editing.
class HotkeyEditControls final : public QWidget {
 public:
  explicit HotkeyEditControls(QWidget* parent);
  void set_command(const QString& id, HotkeyBinding value);
  void start_recording();
  std::function<void(HotkeyBinding)> proposed;
 protected:
  void resizeEvent(QResizeEvent* event) override;
 private:
  void update_compact_controls();
  QString id_;
  HotkeyBinding value_;
  HotkeyRecorder* recorder_{};
  QComboBox* trigger_{};
  QPushButton* clear_{};
  QPushButton* reset_{};
  QPushButton* no_hold_{};
  QBoxLayout* layout_{};
};
}  // namespace vecto::ui::windows
