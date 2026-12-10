#pragma once
class QFormLayout;
namespace vecto::core { struct EditorServices; struct Uuid; }
namespace vecto::ui::windows {
// Read-only analysis progress of the selected Optical Flow Field (frames analyzed,
// storage, errors). Polls only while its analysis is running.
void add_optical_flow_status_row(QFormLayout& form, core::EditorServices& editor, const core::Uuid& field);
} // namespace vecto::ui::windows
