#pragma once
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QVariant>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QHelpEvent>
#include <QtWidgets/QToolTip>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <functional>
#include <utility>

namespace vecto::ui::windows {
// The orange marking animation keys, on authored fields and Xsheet cells alike.
inline QColor animation_key_color(int alpha = 225) { return {0xDE, 0x91, 0x3F, alpha}; }
inline QColor animation_key_fill() { return {0xDE, 0x91, 0x3F, 28}; }

class AnimationFieldSurface final : public QWidget {
 public:
  enum class State { none, between, current, mixed, disabled };
  explicit AnimationFieldSurface(QWidget* field);
  // `instance_override`: a selected Instance's field holds its own localized value (INSTANCE-002).
  // `solved`: the field shows a Solved Camera's result, read-only (solved_camera_field.hpp).
  void setState(State state,bool preserve_color,bool graph_driven=false,bool instance_override=false,bool solved=false);
 protected:
  bool eventFilter(QObject*,QEvent* event) override;
  void paintEvent(QPaintEvent*) override;
 private:
  [[nodiscard]] static QRect surface_rect(const QWidget& field);
  State state_{State::none}; bool preserve_color_{}, graph_driven_{}, instance_override_{}, solved_{};
};

// One application filter, routed by the nearest bound field. Existing menus
// retain their edit/reset actions; menu-less controls get a field-menu fallback.
class AnimationFieldInteraction final : public QObject {
 public:
  using MenuBuilder=std::function<void(QMenu&)>;
  AnimationFieldInteraction(QWidget* field,MenuBuilder menu,std::function<void()> key);
  ~AnimationFieldInteraction() override;
  static void enableHelp(QWidget* scope = nullptr);
  // A locked Instance field (INSTANCE-002): dimmed, the system forbidden cursor, no focus or hover.
  // `dim` off keeps a locked field's value fully legible (a Solved Camera's result).
  static void setLinkLocked(QWidget* field,bool locked,bool dim=true);
 private:
  static AnimationFieldInteraction* binding(QWidget* widget);
  class Broker final : public QObject {
   public:
    explicit Broker(QObject* parent);
   protected:
    bool eventFilter(QObject* object,QEvent* event) override;
   private:
    QPointer<QWidget> pending_; unsigned generation_{};
    QPointer<QWidget> tooltip_field_;
    QPoint tooltip_position_;
  };
  static Broker* broker();
  QPointer<QWidget> field_; MenuBuilder menu_; std::function<void()> key_;
};
} // namespace vecto::ui::windows
