#pragma once
#include "inspector_refresh.hpp"

#include "component_animation_controls.hpp"
#include "object_reference_picker.hpp"
#include "selection_set_reference_ui.hpp"
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

using SelectionSetReferencePicker = TypedReferencePicker<core::SelectionSetRef>;

// A Text Effector's character Selection Set references (Selection Set Fields use name
// rows on their Input tab instead, modifier_input_controls.hpp).
void add_text_effector_selection_controls(QFormLayout& form, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed,
    InspectorRefresh* refresh = nullptr);

}  // namespace vecto::ui::windows
