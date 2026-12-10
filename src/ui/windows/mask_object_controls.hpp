#pragma once

#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <functional>
#include <string>
#include <vector>

class QCheckBox;
class QFormLayout;
class QLabel;
class QPushButton;

namespace vecto::ui::windows {

class CryptomatteMatteList;

// The Object page of selected Mask objects (mask.*): what each masks, its live Source,
// Source Stage, Interpretation, Combine, Strength, Feather, Invert and Position
// (Follow parent / Stay with source). A linked
// Mask's shared settings edit and key its master; Make Unique detaches it. Cryptomatte
// Masks add the Matte List: every object of their layer, checked when matted.
class MaskObjectControls final : public QWidget {
 public:
  MaskObjectControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                     std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  [[nodiscard]] std::vector<core::Uuid> selected_masks() const;
  void finish(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QWidget* body_{};
  QFormLayout* form_{};
  QLabel* target_{};
  QPushButton* select_source_{};
  QCheckBox* show_source_{};
  QPushButton* make_unique_{};
  CryptomatteMatteList* matte_list_{};
  InspectorRefresh refresh_;
  EditGesture edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_;
};

}  // namespace vecto::ui::windows
