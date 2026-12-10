#pragma once

#include "vecto/core/editor_services.hpp"
#include "../windows/edit_gesture.hpp"
#include "../windows/inspector_refresh.hpp"
#include "../windows/inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QFrame>

#include <functional>

class QCheckBox;
class QComboBox;
class QPushButton;
class QHBoxLayout;

namespace vecto_desktop {

// The canvas-local quick settings of selected Masks in Mask mode: Combine, Invert,
// Strength and Feather (the shared descriptor rows, with keys, Auto Key and linked
// masters as in Attributes), the session's coverage display (This Mask or All Masks on
// its target, as Heat Map, Greyscale or Spectrum), then Show Source and Select Source.
class MaskQuickBar final : public QFrame {
 public:
  MaskQuickBar(vecto::core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
               std::function<void(QString)> failed, QWidget* parent);
  // Shown in Mask mode while only Masks are selected.
  void sync();

 private:
  vecto::core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QHBoxLayout* row_{};
  QWidget* fields_{};
  QHBoxLayout* fields_row_{};
  QCheckBox* show_source_{};
  QPushButton* select_source_{};
  QComboBox* scope_{};
  QComboBox* display_{};
  vecto::ui::windows::InspectorRefresh refresh_;
  vecto::ui::windows::EditGesture edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const vecto::core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  vecto::ui::windows::InspectorRowFactory rows_;
};

}  // namespace vecto_desktop
