#pragma once
// 3D solid commands: make the selected objects 3D (solid tags) and remove their tags;
// create shadow catchers and place them around the 3D objects; create area lights and
// choose the selected layers' environment image.
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/solid_scene.hpp"

#include <optional>
#include <string>

namespace vecto::core {

class EditorCore;

// Owned by Editor as `solids`; borrows the owning Editor, which outlives it.
class SolidCommands final {
 public:
  explicit SolidCommands(EditorCore& editor) noexcept : editor_(editor) {}
  SolidCommands(const SolidCommands&) = delete;
  SolidCommands& operator=(const SolidCommands&) = delete;
  // Makes every unlocked eligible selected object 3D in one undoable action: each
  // gets a solid tag whose base color is seeded once from its evaluated fill, and its 3D
  // (spatial) switch is enabled so it shows as a 2.5D card. Objects that are already
   // 3D keep their tag; ineligible objects are skipped with a reason. Loose eligible
   // hierarchy roots share one new 3D Layer, preserving the original selection.
  ActionResult make_3d();
  // Removes the solid tags (and their solid.* tracks) of the unlocked selected
  // objects in one undoable action. The 3D switch and placement stay authored.
  ActionResult remove_3d();
  // Empty when the object can be made 3D, else why not: an object is eligible when
  // it produces closed filled area (solid_eligibility in solid_editor.cpp).
  [[nodiscard]] std::string eligibility(const Uuid& owner) const;
  // Whether make_3d() or remove_3d() would change an object of the selection.
  [[nodiscard]] bool can_make_3d() const;
  [[nodiscard]] bool can_remove_3d() const;

  // Creates a Shadow Catcher (a Null carrying a PlaneIntent) in one undoable action.
  // It lies on the artboard plane (z = 0) and covers the artboard: Forward solids rest
  // on the page, so the page is "behind" them and catches every shadow cast on it.
  // Selection-aware creation is Normal; Child and Sibling insert like any Null; a
   // catcher never wraps the selection. Resolve that insertion first, then retain
   // its enclosing layer or wrap the new branch in the same transaction.
  ActionResult create_shadow_catcher(CreationMode mode = CreationMode::selection_aware);
  // One-shot placement of the unlocked selected catchers on a face of the box around
  // the selected 3D objects (every 3D object of the catcher's artboard when none is
  // selected), with a margin of the box's largest extent. Writes the catchers'
  // ordinary Transform and Width/Height through ordinary property edits (keys follow
  // active tracks and Auto Key) as one undoable action; there is no live link.
  ActionResult place_shadow_catchers(CatcherPlacement placement);
  [[nodiscard]] bool can_place_shadow_catchers() const;

  // Creates an Area Light (a Null carrying an AreaLightIntent) in one undoable action,
  // with the shared modifier-key insertion rules of shadow catchers. Normal creation
  // places it above and in front of the artboard, aimed at the artboard centre
  // (area_light_default_placement in solid_lighting_editor.cpp).
  ActionResult create_area_light(CreationMode mode = CreationMode::selection_aware);
  // The selected layer owners' environment image: an image of the document (usually a
  // hidden, linked Radiance HDR or OpenEXR panorama) used while its Environment is
  // Image; nullopt clears it. One undoable action; not animated (a reference).
  ActionResult set_environment_image(std::optional<Uuid> image);

 private:
  friend class Editor;
  EditorCore& editor_;
  mutable SolidSourceCache sources_;
};

}  // namespace vecto::core
