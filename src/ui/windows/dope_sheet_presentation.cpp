#include "dope_sheet_presentation.hpp"
#include "timeline_drawing_lane.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <algorithm>
#include <QtCore/QSettings>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QTreeWidget>
namespace vecto::ui::windows {
DopeSheetPresentation::DopeSheetPresentation(core::EditorServices& editor, TimelineDrawingLane& lane,
    QTreeWidget& tree, std::function<void()> changed) : QObject(&tree), editor_(editor) {
  view_ = std::clamp(QSettings().value("timeline/drawingView", 0).toInt(), 0, 2);
  lane.set_view(view_);
  auto* layout = new QHBoxLayout(tree.header()->viewport());
  layout->setContentsMargins(4, 3, 4, 3); layout->setSpacing(4);
  auto* mode = new QComboBox(tree.header()->viewport());
  mode->setObjectName("dopeSheetView"); mode->addItems({"Properties", "Drawings", "Timing"});
  mode->setCurrentIndex(view_); mode->setAccessibleName("Dope Sheet view");
  mode->setToolTip(attribute_tooltip("timeline.tween.view")); bind_attribute_help(mode, "timeline.tween.view");
  layout->addWidget(mode, 1);
  auto* size = new QComboBox(tree.header()->viewport());
  size->setObjectName("dopeSheetRowSize"); size->addItems({"Small", "Medium", "Large"});
  size->setCurrentIndex(drawing_row_size()); size->setEnabled(view_ != 2);
  size->setAccessibleName("Drawing row size"); size->setToolTip(attribute_tooltip("timeline.tween.row_size"));
  bind_attribute_help(size, "timeline.tween.row_size"); layout->addWidget(size);
  connect(mode, &QComboBox::currentIndexChanged, this, [this, &lane, size, changed](int index) {
    view_ = index; lane.set_view(index); size->setEnabled(index != 2);
    QSettings().setValue("timeline/drawingView", index); changed();
  });
  connect(size, &QComboBox::currentIndexChanged, this, [changed](int index) {
    drawing_row_size() = index; QSettings().setValue("timeline/drawingRowSize", index); changed();
  });
}
bool DopeSheetPresentation::includes(const core::Uuid& id) const {
  const auto& document = editor_.session.document();
  const auto* group = document.find_group(id);
  // Edit Source lists only the edited clip's objects, whose keys and drawings show on its own frames.
  if (const auto* clip = core::animation_clip_source_edit(document)) {
    if (group && group->drawing_sheet) return core::drawing_sheet_edits_source(document, id);
    return properties() && core::animation_clip_binding_for_target(*clip, id) != nullptr;
  }
  return properties() || (group && group->drawing_sheet);
}
}
