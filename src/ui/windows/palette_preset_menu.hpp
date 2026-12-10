#pragma once
#include "vecto/core/dither_filter.hpp"
#include <functional>
#include <vector>
class QMenu;
class QString;
namespace vecto::ui::windows {
// Menus own their rows. Callbacks are connected to the owning menu's lifetime.
void populate_palette_presets(QMenu& menu,
    std::function<void(const core::PalettePatch&)> preview,
    std::function<void(const core::PalettePatch&)> accept);
core::PalettePatch palette_color_patch(const std::vector<core::Color>& colors);
// Stages and validates an ASE file before any editor command is issued.
std::vector<core::Color> read_palette_ase(const QString& file);
}
