#pragma once
#include "property_reset.hpp"

#include "vecto/core/blend_mode.hpp"

#include <QtCore/QEvent>
#include <QtCore/QTimer>
#include <QtGui/QColor>
#include <QtGui/QEnterEvent>
#include <QtGui/QFocusEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/QHideEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPaintEvent>
#include <QtGui/QPalette>
#include <QtGui/QScreen>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

class BlendModePopup;

class BlendModePreviewButton final : public QPushButton {
 public:
  BlendModePreviewButton(vecto::core::BlendMode mode, BlendModePopup& popup,
                         QWidget* parent);
  [[nodiscard]] vecto::core::BlendMode mode() const noexcept;

 protected:
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void focusInEvent(QFocusEvent* event) override;
  void focusOutEvent(QFocusEvent* event) override;

 private:
  vecto::core::BlendMode mode_;
  BlendModePopup& popup_;
};

class BlendModePopup final : public QFrame {
 public:
  using ModeCallback = std::function<void(vecto::core::BlendMode)>;

  explicit BlendModePopup(QWidget* parent = nullptr);

  void setCallbacks(ModeCallback preview, std::function<void()> cancel,
                    ModeCallback commit);

  void setCurrentMode(core::BlendMode mode);

  void setAllowPassThrough(bool allow);

  void showAt(QWidget* anchor);

  void preview(core::BlendMode mode);

  void deferCancel(core::BlendMode mode);

  void editValue(core::BlendMode mode);

  void commit(core::BlendMode mode);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

  void hideEvent(QHideEvent* event) override;

 private:
  static QVBoxLayout* column();

  void add_section(QVBoxLayout* layout, QString title,
                   std::initializer_list<core::BlendMode> modes);

  std::vector<BlendModePreviewButton*> visible_buttons() const;

  std::vector<BlendModePreviewButton*> buttons_;
  BlendModePreviewButton* pass_through_{};
  ModeCallback preview_, commit_;
  std::function<void()> cancel_;
  std::optional<core::BlendMode> previewing_;
  core::BlendMode current_{core::BlendMode::normal};
  bool committed_{};
};







class BlendModeButton final : public QToolButton {
 public:
  explicit BlendModeButton(QWidget* parent = nullptr);

  void setDefaultValue(core::BlendMode value);
  void setCallbacks(BlendModePopup::ModeCallback preview,
                    std::function<void()> cancel,
                    BlendModePopup::ModeCallback commit);
  void setMode(core::BlendMode mode, bool mixed);
  void setAllowPassThrough(bool allow);
  [[nodiscard]] core::BlendMode mode() const noexcept;
  // Built on first use: most buttons are never opened.
  [[nodiscard]] BlendModePopup* popup() const;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  mutable BlendModePopup* popup_{};
  BlendModePopup::ModeCallback preview_, commit_;
  std::function<void()> cancel_;
  bool allow_pass_through_{true};
  core::BlendMode mode_{core::BlendMode::normal};
  bool mixed_{};
  core::BlendMode default_mode_{core::BlendMode::normal};
  bool default_bound_{};
};

}  // namespace vecto::ui::windows
