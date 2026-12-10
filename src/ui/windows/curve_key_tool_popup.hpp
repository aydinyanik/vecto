#pragma once

#include "vecto/core/animation_key_tools.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtCore/QString>
#include <functional>

class QDialog;
class QWidget;
namespace vecto::ui::windows {
QString curve_key_tool_name(core::AnimationKeyTool);
const char16_t* curve_key_tool_icon(core::AnimationKeyTool);
// The popup borrows the desktop's editor and is owned by the anchor's window.
// Commands without settings execute immediately and return nullptr.
QDialog* show_curve_key_tool(core::EditorServices&, core::AnimationKeyTool, QWidget* anchor,
    std::function<void(const core::ActionResult&)> command);
} // namespace vecto::ui::windows
