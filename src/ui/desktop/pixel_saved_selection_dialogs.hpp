#pragma once
// Selection › Save Selection… and Load Selection… on the Pixel Select bar: named
// selections kept in the document, like channels.

class QWidget;

namespace vecto::core {
struct EditorServices;
}
namespace vecto::ui::windows {
class ProductCanvas;
}

namespace vecto_desktop {

// Asks for a name and saves the active selection under it.
void run_save_selection_dialog(QWidget* parent, vecto::core::EditorServices& editor,
                               vecto::ui::windows::ProductCanvas& canvas);
// Picks a saved selection, how it combines and whether it is inverted, then loads
// it onto the selected Paint Layer; Delete removes the chosen saved selection.
void run_load_selection_dialog(QWidget* parent, vecto::core::EditorServices& editor,
                               vecto::ui::windows::ProductCanvas& canvas);

}  // namespace vecto_desktop
