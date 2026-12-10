#pragma once

#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <functional>
#include <string_view>

class QFormLayout;
class QPushButton;

namespace vecto::ui::windows {

// The 3D settings of the selection: the shape of 3D primitives (primitive3d.*), the
// Modeling, Material and Ambient Occlusion settings of solid tags (solid.*) with
// Remove 3D, the Shadow Catcher, Catcher Material and Catcher Ambient Occlusion
// settings of catchers (plane.*) with their one-shot placement presets, and the Area
// Light settings of lights (area_light.*). Each family shows only when the selection
// holds it. The desktop hosts one instance on the 3D tab of objects made 3D and one on
// the Object tab of selections made only of 3D primitives, catchers and area lights.
// A selection holding a 3D primitive shows no solid Material section (primitives take
// Material tags); Receive Shadows then ends the page in its own Shadows section.
// Rows that do not apply to the shown (sampled) mode are left out: 3D Extrude hides
// Inflate Amount, Inflate hides Depth and Bevel Radius, and an unchecked Angle Limit
// hides Smoothing Angle. A mixed value shows every row.
class SolidControls final : public QWidget {
 public:
  SolidControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  [[nodiscard]] bool shown(std::string_view id);
  // The one-shot catcher placement buttons, ending the Shadow Catcher section.
  void add_placements();
  static constexpr std::string_view kCatcherSection = "Shadow Catcher";
  // The section a row is listed under on this page.
  [[nodiscard]] std::string_view section_of(const core::PropertyDescriptor& descriptor) const;
  // Whether the shown selection holds a 3D primitive (no solid Material section).
  bool primitive_selected_{};
  void finish(const core::ActionResult& result);
  void reset_parametric_number(std::string_view property);

  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QWidget* body_{};
  QFormLayout* form_{};
  QPushButton* remove_{};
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
