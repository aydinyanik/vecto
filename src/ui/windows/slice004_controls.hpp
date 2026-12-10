#pragma once

#include "vecto/core/editor_types.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"

#include <QtGui/QResizeEvent>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <functional>

namespace vecto::ui { class NumericField; }

namespace vecto::ui::windows {

class Slice004Controls final : public QWidget {
 public:
  Slice004Controls(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void(QString)> failed, QWidget* parent = nullptr);

  void refresh();

 protected:
  void resizeEvent(QResizeEvent* event) override;

 private:
  void apply(core::PropertyEdit edit);
  void layout_rows();
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLabel *summary_{}, *winding_label_{}, *exit_label_{}, *output_label_{}, *punch_title_{};
  QCheckBox *enabled_{}, *top_fill_{}, *use_motion_{};
  QComboBox *mode_{}, *winding_{}, *exit_{}, *output_{};
  ui::NumericField* direction_{};
  AuthoredControlBindings bindings_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }};
};

}  // namespace vecto::ui::windows
