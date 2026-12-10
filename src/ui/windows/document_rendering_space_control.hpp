#pragma once

#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtWidgets/QComboBox>

#include <functional>

namespace vecto::ui::windows {

// The document's 3D rendering space: the linear RGB space the path tracer transports
// light in (ACEScg or Linear Rec.2020). Choosing another runs Convert 3D Rendering
// Space, one undoable document edit; it is refused (and the choice reverts) when a 3D
// material or light color, authored or keyed, lies outside the new space.
class DocumentRenderingSpaceControl final : public QComboBox {
 public:
  DocumentRenderingSpaceControl(core::EditorServices& editor,
                                std::function<void(const core::ActionResult&)> applied, QWidget* parent = nullptr);

  void refresh();

 private:
  core::EditorServices& editor_;
  std::function<void(const core::ActionResult&)> applied_;
};

}  // namespace vecto::ui::windows
