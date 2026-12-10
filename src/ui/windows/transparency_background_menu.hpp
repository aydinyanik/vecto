#pragma once
#include "../../renderer/skia_scene_draw.hpp"
#include <QtWidgets/QMenu>
#include <functional>

namespace vecto::ui::windows {
void populate_transparency_choices(QMenu& menu,renderer::TransparencyBackground current,
    QObject* receiver,std::function<void(renderer::TransparencyBackground)> changed);

// One menu-item-high row of four clickable swatches (Checkerboard Light, Checkerboard
// Dark, White, Black), each painted as the background it chooses. Inserted before
// `before`, or appended when it is null. Clicking a swatch calls `changed` and closes
// the menu.
void insert_transparency_swatch_row(QMenu& menu,QAction* before,
    renderer::TransparencyBackground current,
    std::function<void(renderer::TransparencyBackground)> changed);
}
