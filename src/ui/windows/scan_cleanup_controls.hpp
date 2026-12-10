#pragma once

#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <functional>

class QFormLayout;
class QPushButton;

namespace vecto::ui::windows {

// The Object page of scanned Drawing Layers (docs/features/painting-and-animation.md
// Stage 12a): Paper Cleanup (drawing.scan.*, keyable) applied live to the layer's scans,
// and Register Scans… to line them up by their register marks.
class ScanCleanupControls final : public QWidget {
 public:
  ScanCleanupControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                      std::function<void(QString)> failed, std::function<void()> register_scans,
                      QWidget* parent = nullptr);
  void refresh();

 private:
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QWidget* body_{};
  QFormLayout* form_{};
  QPushButton* register_{};
  InspectorRefresh refresh_;
  EditGesture edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_;
};

}  // namespace vecto::ui::windows
