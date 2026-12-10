#pragma once
#include <QtCore/QObject>
#include <QWidget>
#include <functional>
class QCheckBox;
namespace vecto::ui::windows {
// Application-owned preference, never document state. Lives under QApplication.
// When off, the desktop publishes no automation endpoint for Python or MCP clients.
class AutomationPreferences final : public QObject {
  Q_OBJECT
 public:
  explicit AutomationPreferences(QObject* parent);
  [[nodiscard]] bool enabled() const noexcept { return enabled_; }
  bool set_enabled(bool enabled);
 signals:
  void changed();
 private:
  bool enabled_{true};
};
AutomationPreferences& automation_preferences();

class AutomationSettingsPage final : public QWidget {
 public:
  explicit AutomationSettingsPage(QWidget* parent = nullptr);
  bool dirty() const;
  QString apply();
  std::function<void()> changed;
 private:
  QCheckBox* enabled_{};
};
} // namespace vecto::ui::windows
