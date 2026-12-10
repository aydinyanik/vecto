#pragma once
#include <QWidget>
#include <functional>
class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
namespace vecto::ui::windows {
void initialize_video_preferences();
class VideoSettingsPage final : public QWidget {
 public:
  explicit VideoSettingsPage(QWidget* parent = nullptr);
  bool dirty() const;
  QString apply();
  std::function<void()> changed;
 private:
  QComboBox* runtime_{};
  QLineEdit* directory_{};
  QPushButton* browse_{};
  QCheckBox* builtin_{};
};
} // namespace vecto::ui::windows
