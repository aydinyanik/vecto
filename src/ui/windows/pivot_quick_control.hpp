#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "../field_menu_command.hpp"
#include "alignment_preview_button.hpp"
#include "ui_icons.hpp"

#include <QtWidgets/QFrame>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>
#include <array>
#include <functional>

namespace vecto::ui::windows {

class PivotQuickControl final : public QFrame {
 public:
  PivotQuickControl(core::EditorServices& editor, std::function<void()> changed,
      std::function<void()> preview_changed, std::function<void(QString)> failed,
      QWidget* parent = nullptr);

  void refresh();

 private:
  QPushButton* make_choice(const QString& label, core::GeneratedMemberAnchor location, QWidget* parent);
  void preview(AlignmentPreviewButton* choice, core::GeneratedMemberAnchor location);
  void cancel_preview();
  void open_menu();
  void set_menu_active(bool active);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void()> preview_changed_;
  std::function<void(QString)> failed_;
  QToolButton *button_{}, *arrow_{};
  QMenu* menu_{};
  QPushButton* baseline_{};
  AlignmentPreviewButton* preview_choice_{};
};

} // namespace vecto::ui::windows
