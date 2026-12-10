#pragma once
// Edit › Compositing Precision: the document's canvas/output precision
// (vecto/core/compositing_precision.hpp).

#include "vecto/core/editor_services.hpp"
#include "vecto/core/action_result.hpp"

#include <functional>

class QMenu;

namespace vecto_desktop {
// `applied` receives each command result (warnings and panel refresh are the caller's).
void add_compositing_precision_menu(QMenu& edit, vecto::core::EditorServices& editor,
                                    std::function<void(const vecto::core::ActionResult&)> applied);
}  // namespace vecto_desktop
