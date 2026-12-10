#pragma once
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"
#include <QtCore/QPointer>
#include <QtWidgets/QWidget>
#include <array>
#include <functional>
class QFormLayout;
class QLabel;
class QPushButton;

namespace vecto::ui::windows {
// Inspector rows of selected Gaussian Splat references (gaussian-splats.md 3.2), built
// from the shared "splat.*" property catalog, so editing, keys, Auto Key and mixed
// multi-selection go through the shared property path.
class SplatControls final : public QWidget {
 public:
  SplatControls(core::EditorServices&, std::function<void()> changed, std::function<void()> preview,
                std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  [[nodiscard]] std::optional<core::PropertyValue> default_value(std::string_view id) const;
  // Cast and Receive Shadows only act while Light Response is above 0 (gaussian-splats.md 7).
  void update_shadow_rows();
  // The Points group (gaussian-splats.md section 12): Mesh, which becomes Stop while a mesh is
  // built, and a line with the selected points or the job's state.
  void add_points_row();
  void update_points_row();
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QFormLayout* form_{};
  InspectorRefresh refresh_;
  EditGesture edit_;
  InspectorRowFactory rows_;
  std::array<QPointer<QWidget>, 2> shadow_rows_{};
  QPointer<QPushButton> mesh_;
  QPointer<QLabel> points_status_;
};
}  // namespace vecto::ui::windows
