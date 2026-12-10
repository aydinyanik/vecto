#pragma once
class QMenu;
namespace vecto::ui::windows {
class ProductCanvas;
// Transient viewport options; no document edit or animation binding.
void populate_particle_viewport_menu(QMenu&,ProductCanvas&);
}
