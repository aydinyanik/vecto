#pragma once
// The 3D Layer's Export tab (docs/features/alembic.md section 14): the File > Export 3D Layer
// settings in groups (General, Camera, Meshes, Particles, Point Clouds, Nulls), stored on the
// layer and not animated, then the Export 3D Layer button with the running export's progress.
#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>

class QFormLayout;
class QLabel;
class QPushButton;

namespace vecto::ui::windows {
// The 3D Layer File > Export 3D Layer exports: the selected 3D Layer, else the one enclosing the
// primary selection.
[[nodiscard]] std::optional<core::Uuid> layer_3d_export_target(const core::EditorServices&);
// Asks for the Alembic file (overwrite confirmed) and starts the export. Returns an error to
// show, or empty when it started or the file dialog was cancelled.
QString run_layer_3d_export(core::EditorServices&, const core::Uuid& layer, QWidget* parent);

class Layer3DExportControls final : public QWidget {
 public:
  Layer3DExportControls(core::EditorServices& editor, std::function<void()> changed,
                        std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  void rebuild_rows();
  void update_status();

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QWidget* body_{};
  QFormLayout* form_{};
  QPushButton* export_{};
  QPushButton* cancel_{};
  QLabel* status_{};
  QTimer poll_;
  std::uint64_t seen_generation_{};
  InspectorRefresh refresh_;
  EditGesture edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_;
};
}  // namespace vecto::ui::windows
