#pragma once

#include "renderer/canvas_background_palette.hpp"

namespace vecto::ui::windows {

enum class UiTheme;
renderer::CanvasBackgroundPalette canvas_background_palette(UiTheme theme);

renderer::CanvasBackgroundPalette canvas_theme_palette();

}  // namespace vecto::ui::windows
