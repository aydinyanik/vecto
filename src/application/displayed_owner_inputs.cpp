#include "displayed_owner_inputs.hpp"

#include "vecto/core/artboard_dependencies.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::core {

const Document& DisplayedOwnerInputs::get() const {
  if (!editor_.evaluation_.continuous()) return editor_.session.evaluated_document();
  if (!sampled_) {
    const auto& source = editor_.evaluation_source();
    auto owners = owners_(context_, source);
    // Published frames sample only their artboard's animation scope and leave other owners
    // authored. These edits cannot change that scope, so the shown frame's applies.
    const auto& shown = editor_.evaluation_.frame();
    if (shown.scope && shown.sampled && shown.sampled->id() == source.id())
      std::erase_if(owners, [&](const Uuid& owner) {
        return !source.surface_materials.find(owner) && !artboard_scope_includes(source, *shown.scope, owner);
      });
    sampled_.emplace(sampled_owners_at_frame(source, editor_.timeline_.current_frame, owners));
  }
  return sampled_->document();
}

}  // namespace vecto::core
