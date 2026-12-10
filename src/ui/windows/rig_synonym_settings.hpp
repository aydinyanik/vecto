#pragma once
// The per-user synonym list for Suggest Chains (plan section 10.6, item 4): an application
// setting, the starter list until the user installs another. Suggestions only. Edited in
// Settings ▸ Rigging (rigging_settings_page.hpp).
#include "vecto/core/rig_name_words.hpp"

namespace vecto::ui::windows {
[[nodiscard]] core::RigSynonyms installed_rig_synonyms();
// Saves `synonyms` as the user's list (the starter list clears the setting); false when
// the settings could not be written.
[[nodiscard]] bool install_rig_synonyms(const core::RigSynonyms& synonyms);
}  // namespace vecto::ui::windows
