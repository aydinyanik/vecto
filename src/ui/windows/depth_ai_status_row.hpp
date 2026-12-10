#pragma once
class QFormLayout;
namespace vecto::core { struct EditorServices; struct Uuid; }
namespace vecto::ui::windows {
// Analysis progress of the selected Depth (AI) Field, with the button that opens the model
// manager. Selecting the Field starts its analysis when the model is installed.
void add_depth_ai_status_row(QFormLayout& form, core::EditorServices& editor, const core::Uuid& field);
} // namespace vecto::ui::windows
