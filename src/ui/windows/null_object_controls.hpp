#pragma once

#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <functional>
#include <string_view>
#include <vector>

class QFormLayout;
class QLabel;

namespace vecto::ui::windows {

// The Object page of selected plain Nulls (a character's Definition, Actions and Game Export
// are on its own Character tab, CharacterPage): the Rig Shape (null.*) drawn on the canvas
// while View › Helpers is on and never rendered or exported. None shows only Shape;
// Value and Decimals belong to Numeric, which has no Fill. A mixed Shape shows every row.
class NullObjectControls final : public QWidget {
 public:
  NullObjectControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                     std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();
  // Beauty Pass Only (PASS-001) for the selected Render Passes groups; the desktop supplies it
  // where linked images are built (it reads each group's EXR pass list). Unset hides the button.
  // Image sequence settings of a Render Passes group whose images are frames of one render.
  void set_sequence_controls(class ImageSequenceControls* controls);
  void set_single_pass_action(std::function<core::ActionResult(const std::vector<core::Uuid>&)> action) {
    single_pass_ = std::move(action);
  }

 private:
  void refresh_render_passes();
  void refresh_live_fill();
  [[nodiscard]] bool shown(std::string_view id);

  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QWidget* body_{};
  QFormLayout* form_{};
  QWidget* render_passes_{};
  QWidget* live_fill_{};  // Expand Live Fill, for selected Live Fills
  class ImageSequenceControls* sequence_{};
  QLabel* note_{};  // what a Rig Shape is, while one is chosen
  std::function<core::ActionResult(const std::vector<core::Uuid>&)> single_pass_;
  InspectorRefresh refresh_;
  // The color picker reads its own state after commit returns, and the changed
  // callback can rebuild this page: defer it.
  EditGesture edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_;
};

}  // namespace vecto::ui::windows
