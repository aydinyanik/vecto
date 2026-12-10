#pragma once
// Render > Pixel Art: Pixel Snap, Anti-aliasing and Upscale of the active artboard's
// active render setting, the same values as the Render Settings pixel-art fields.

#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_services.hpp"

#include <functional>

class QMenu;
class QWidget;

namespace vecto_desktop {
// `applied` receives each command result (warnings and panel refresh are the caller's).
void add_pixel_art_menu(QMenu& render, QWidget& window, vecto::core::EditorServices& editor,
                        std::function<void(const vecto::core::ActionResult&)> applied);
}  // namespace vecto_desktop
