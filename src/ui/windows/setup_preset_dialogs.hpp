#pragma once
#include "vecto/application/native_asset.hpp"
#include <vector>
class QFormLayout;
class QTreeWidget;
class QWidget;

namespace vecto::ui::windows {
class SetupInterfaceEditor;
// Save dialog section listing the captured hierarchy with an Input checkbox per object. Checked
// objects become the preset inputs in hierarchy order (docs/plans/setup-presets.md section 3);
// `checked` pre-ticks objects, e.g. the existing inputs when an asset is edited.
// With `expose`, each object row gets a [+] parameter picker and the row becomes the three-column
// Objects | Interface | Settings layout.
QTreeWidget* add_setup_input_editor(QFormLayout&, QWidget& dialog, const core::Document&,
    const std::vector<core::Uuid>& roots, const std::vector<core::Uuid>& checked = {},
    SetupInterfaceEditor* expose = nullptr, const std::vector<application::SetupInput>& saved = {});
// Inputs in source-document ids, ready for capture_native_asset. The last input takes any extra objects.
std::vector<application::SetupInput> setup_inputs(const QTreeWidget&);
// Selected objects fill the inputs in selection order; extra objects join the last input.
std::vector<application::SetupInputAssignment> setup_assignments(
    const core::Document&, const application::NativeAssetInfo&, const std::vector<core::Uuid>& selection);
}  // namespace vecto::ui::windows
