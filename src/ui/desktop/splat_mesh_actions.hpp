#pragma once
// Mesh Selected and Mesh All for a selected Gaussian Splat (gaussian-splats.md section 12): the
// top bar's actions in place of Fill and Stroke, which a point cloud does not have. Shown on the
// Pixel Select bar too, beside the shapes that select the points. While a mesh is built, Stop.
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>

class QPushButton;

namespace vecto::core {
struct EditorServices;
struct Uuid;
}  // namespace vecto::core

namespace vecto_desktop {

class SplatMeshActions final : public QWidget {
 public:
  // `failed` shows a refused start; `changed` runs after a start or stop.
  SplatMeshActions(vecto::core::EditorServices& editor, std::function<void(QString)> failed,
                   std::function<void()> changed, QWidget* parent);

  // The Gaussian Splat the actions mesh: the single selected one, if any.
  [[nodiscard]] static std::optional<vecto::core::Uuid> target(const vecto::core::EditorServices& editor);

  // Shows the buttons that apply now: enabled states, and Stop while a mesh is built.
  void refresh();

 private:
  void start(bool all);

  vecto::core::EditorServices& editor_;
  std::function<void(QString)> failed_;
  std::function<void()> changed_;
  QPushButton* mesh_selected_{};
  QPushButton* mesh_all_{};
  QPushButton* stop_{};
};

}  // namespace vecto_desktop
