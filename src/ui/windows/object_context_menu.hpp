#pragma once

#include "ui_icons.hpp"
#include "composition_commands.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/knife.hpp"
#include "vecto/core/paint_layer_commands.hpp"

#include <QtCore/QMimeData>
#include <QtGui/QClipboard>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

inline constexpr auto kVectoObjectClipboardMime =
    "application/x-vecto-object-snapshot";

std::vector<core::Uuid> copied_object_ids();
bool clipboard_has_image();
std::vector<core::Uuid> selected_visual_objects(const core::EditorServices& editor);

void add_mask_action(QMenu&, core::EditorServices&, std::function<void()> changed,
                     std::function<void(QString)> failed, bool focused_effect = true);

void add_selection_object_creation(QMenu&, core::EditorServices&, std::function<void()> changed,
    std::function<void(QString)> failed);

// False when nothing was copied (nothing selected, or the copy failed and said why).
bool copy_selected_objects(const core::EditorServices& editor);
// Copied pixels (Edit › Copy/Cut with a pixel selection) live in the process;
// the system clipboard holds a marker, so a later copy anywhere replaces them.
void mark_clipboard_pixels();
[[nodiscard]] bool clipboard_holds_pixels();
core::ActionResult paste_copied_objects(core::EditorServices& editor);

// Rasterize uses the Final output renderer, which the desktop window installs;
// without one the Rasterize actions are disabled.
void set_branch_rasterizer(core::BranchRasterizer rasterizer);
[[nodiscard]] bool branch_rasterizer_available() noexcept;
// The installed renderer itself, for the automation bridge's Rasterize Image and Content-Aware Fill (API-037).
[[nodiscard]] core::BranchRasterizer installed_branch_rasterizer();
// Rasterizes the selection into Paint Layers; `keep_source` keeps the sources.
core::ActionResult rasterize_selection(core::EditorServices& editor, bool keep_source);
// Rasterize Image: the selected images become Paint Layers of their own pixels; children stay live.
core::ActionResult rasterize_images(core::EditorServices& editor);
// Trim: clears the pixels of `targets` past their artboard or bleed edge at the current frame.
[[nodiscard]] core::TrimReport trim_objects(core::EditorServices& editor, const std::vector<core::Uuid>& targets,
                                            core::TrimBounds bounds);
// Whether Trim has anything to work on in the selection, or (`all`) in the document.
[[nodiscard]] bool can_trim(const core::EditorServices& editor, bool all);
// Apply Scale: the selected images and Paint Layers bake their Transform scale into their
// pixels and return to 100%. Available when one of them is scaled or has Scale keys.
[[nodiscard]] bool selection_can_apply_scale(const core::EditorServices& editor);
core::ActionResult apply_scale(core::EditorServices& editor);
// Load Selection from an object's shape (Object Manager thumbnail gestures).
core::ActionResult load_pixel_selection(core::EditorServices& editor, const core::Uuid& source,
                                        core::PixelSelectionCombine combine, bool invert);
// Content-Aware Fill's Sample All Layers: the visible artwork on `layer`'s pixel grid.
core::ActionResult sample_visible_pixels(core::EditorServices& editor, const core::Uuid& layer, core::PixelRect rect,
                                         core::ContentFillImage& out);

void populate_default_object_menu(
    QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QMenu* physics_menu = nullptr,
    std::function<void(const core::Uuid&)> frame_source = {},
    std::function<void()> paste_image = {}, QMenu* constraints_menu = nullptr);

// Fills the Convert menu shared by the object context menus and the Quick Toolbar:
// Release, Collapse, Rasterize, Make/Remove 3D and Create Artboard from Selection.
void populate_convert_menu(QMenu& convert, core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* dialog_parent);

// True when the selection holds a rectangle or primitive that Convert to Curves accepts.
[[nodiscard]] bool selection_convertible_to_curves(const core::EditorServices& editor);
// True when the selection holds Text that Convert Glyphs to Curves accepts.
[[nodiscard]] bool selection_has_text(const core::EditorServices& editor);
// True when Merge Curves has two or more objects, or one object that converts to several curves.
[[nodiscard]] bool selection_can_merge_curves(const core::EditorServices& editor);
// Puts a primitive Convert to Curves entry first in `convert_menu`.
void insert_convert_to_curves(QMenu& convert_menu, const QString& object_name, std::function<void()> convert);
// Puts a primitive Convert to Curves entry first in the Convert submenu that
// populate_default_object_menu built in `menu`.
void add_convert_to_curves(QMenu& menu, const QString& object_name, std::function<void()> convert);

// True when Create Mask from Object has a selected object that is not already a Mask or effector.
[[nodiscard]] bool selection_can_create_mask(const core::EditorServices& editor);

}  // namespace vecto::ui::windows
