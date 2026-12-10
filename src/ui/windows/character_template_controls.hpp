#pragma once
// Character templates in the Character section (retargeting R1; plan sections 10.1 and 10.6
// item 2): the section's ⋯ menu starts a definition from a template, saves the character as
// one, exports one to the Asset Library, renames and deletes them. A template's suggestion
// stays pending, like Suggest Chains, until Accept.
#include "vecto/core/action_result.hpp"
#include "vecto/core/character_template.hpp"

#include <functional>

class QToolButton;
class QWidget;
namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

// Shows `pattern`'s suggestion for `owner` as the pending one (installed synonym list).
void suggest_character_from_template(core::EditorServices&, const core::Uuid& owner,
                                     const core::CharacterTemplate& pattern);

// Export Template to Asset Library: the main window's Assets panel saves the template with this
// ID. Without one (no Asset Library in the build) the menu item is unavailable.
void set_character_template_exporter(std::function<void(const core::Uuid&)> exporter);

struct CharacterMoreActions final {
  std::function<core::Uuid()> owner;                    // the character the section shows
  std::function<void(const core::ActionResult&)> report;  // after an edit
  std::function<void()> suggested;                      // after a pending suggestion appeared
};

// The section's ⋯ button (character.more) and its template menu.
[[nodiscard]] QToolButton* create_character_more_button(core::EditorServices&, QWidget* parent,
                                                        CharacterMoreActions actions);

}  // namespace vecto::ui::windows
