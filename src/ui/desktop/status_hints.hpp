#pragma once
// The status strip's message area: key hints for the active tool and the
// latest status message, warning or error.
#include <QtWidgets/QWidget>

#include <vector>

namespace vecto_desktop {

// One input and what it does. Keys are drawn as caps, except LMB/MMB/RMB/Wheel (mouse
// glyphs) and a trailing "x2" (double-click); Shift/Ctrl/Alt caps light up while held.
struct StatusHint {
  QStringList keys;
  QString action;
  bool operator==(const StatusHint&) const = default;
};

enum class StatusTone { info, warning, error };

class StatusHints final : public QWidget {
 public:
  explicit StatusHints(QWidget* parent);

  void set_hints(const QString& tool, std::vector<StatusHint> hints);
  void set_message(const QString& message, StatusTone tone);
  [[nodiscard]] const QString& message() const noexcept { return message_; }
  [[nodiscard]] StatusTone tone() const noexcept { return tone_; }

 protected:
  void paintEvent(QPaintEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void described();

  QString tool_;
  std::vector<StatusHint> hints_;
  QString message_;
  StatusTone tone_{StatusTone::info};
  Qt::KeyboardModifiers held_;
};

}  // namespace vecto_desktop
