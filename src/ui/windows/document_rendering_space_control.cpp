#include "document_rendering_space_control.hpp"

#include "attribute_tooltips.hpp"

#include "vecto/core/color_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/rendering_space.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>

#include <utility>

namespace vecto::ui::windows {

DocumentRenderingSpaceControl::DocumentRenderingSpaceControl(
    core::EditorServices& editor, std::function<void(const core::ActionResult&)> applied, QWidget* parent)
    : QComboBox(parent), editor_(editor), applied_(std::move(applied)) {
  setObjectName(QStringLiteral("documentRenderingSpace"));
  setAccessibleName(QStringLiteral("Document 3D rendering space"));
  setToolTip(attribute_tooltip(objectName()));
  addItem(QStringLiteral("ACEScg"), static_cast<int>(core::RenderingSpace::acescg));
  addItem(QStringLiteral("Linear Rec.2020"), static_cast<int>(core::RenderingSpace::linear_rec2020));
  connect(this, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    const auto space = static_cast<core::RenderingSpace>(itemData(index).toInt());
    if (space != editor_.session.document().color.rendering_space())
      applied_(editor_.colors.convert_rendering_space(space));
    refresh();  // A refused conversion shows the document's space again.
  });
}

void DocumentRenderingSpaceControl::refresh() {
  const QSignalBlocker block(this);
  setCurrentIndex(findData(static_cast<int>(editor_.session.document().color.rendering_space())));
  setEnabled(!editor_.session.transaction_active() && !editor_.session.text_edit().has_value());
}

}  // namespace vecto::ui::windows
