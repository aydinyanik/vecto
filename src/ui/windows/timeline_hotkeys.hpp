#pragma once

#include <QtCore/QObject>
#include <QtCore/QString>

namespace vecto::ui::windows {
class TimelinePanel;

// Owned by the panel; routes its commands without stealing editor text input.
class TimelineHotkeys final : public QObject {
 public:
  explicit TimelineHotkeys(TimelinePanel& panel);
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  void invoke(const QString& id);
  TimelinePanel& panel_;
};
}  // namespace vecto::ui::windows
