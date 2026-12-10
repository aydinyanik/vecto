#pragma once

#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <functional>

class QComboBox;
class QFormLayout;

namespace vecto::ui::windows {

// Selected layer owners' settings, with shared mixed values, animation and reset.
// Environment Image is a structural reference and intentionally not animated.
class Layer3DControls final : public QWidget {
 public:
  Layer3DControls(core::EditorServices& editor, std::function<void()> changed,
                        std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  // The Environment Image row, after the Environment choice.
  void add_environment_image();
  void finish(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QWidget* body_{};
  QFormLayout* form_{};
  InspectorRefresh refresh_;
  EditGesture edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_;
};

}  // namespace vecto::ui::windows
