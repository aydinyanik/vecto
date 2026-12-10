#pragma once
// Displayed values for edit commands that map them: relative edits, sampled companions, animated ranges.

#include "vecto/core/frame_document.hpp"

#include <optional>
#include <vector>

namespace vecto::core {

class EditorCore;

// During continuous input the published frame may be a step behind, and waiting for the evaluation
// would stall input, so the owners a command reads are sampled from the document the evaluation
// reads, at its frame: the animation inputs that frame will show for them. Owners outside the shown
// frame's artboard scope stay authored, as there. Otherwise this is the evaluated document, which
// waits for a busy evaluation.
class DisplayedOwnerInputs final {
 public:
  // Borrows the editor and `owners` for one command, which publishes its edit only after its last
  // read. `owners(source)` names the owners the command reads, from the document the evaluation
  // reads; it runs at most once, at the first read during continuous input.
  template <class Owners>
  DisplayedOwnerInputs(const EditorCore& editor, const Owners& owners) noexcept
      : editor_(editor), context_(&owners), owners_([](const void* context, const Document& source) {
          return std::vector<Uuid>((*static_cast<const Owners*>(context))(source));
        }) {}
  template <class Owners>
  DisplayedOwnerInputs(const EditorCore&, const Owners&&) = delete;  // would borrow a temporary
  [[nodiscard]] const Document& get() const;

 private:
  const EditorCore& editor_;
  const void* context_;
  std::vector<Uuid> (*owners_)(const void* context, const Document& source);
  mutable std::optional<FrameDocument> sampled_;
};

}  // namespace vecto::core
