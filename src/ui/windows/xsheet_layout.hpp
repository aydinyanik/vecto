#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtGui/QColor>
#include <cstdint>
#include <optional>
#include <set>
#include <vector>

namespace vecto::ui::windows {

enum class XsheetKind : std::uint8_t { notes, drawing, dialogue, camera };

struct XsheetColumn {
  XsheetKind kind{};
  core::Uuid owner, source;
  int x{}, width{};
  // Frames with animation keys on a drawing column's layer and everything inside
  // it, or on the camera; disabled tracks' keys are kept apart.
  std::set<std::int32_t> keys, disabled_keys;
  QColor color;  // the layer's label color
};

// Notes, the scope's Drawing Layers in hierarchy order with their dialogue, then the
// camera. Cached per document, selection, scope and artboard: playback refreshes every frame.
class XsheetColumns final {
 public:
  [[nodiscard]] const std::vector<XsheetColumn>& get(core::EditorServices& editor);
  // Counts rebuilds, so a holder copies the columns only when they changed.
  [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }
  // Label colors live in settings, outside the document's revision.
  void invalidate() noexcept { stamp_.reset(); }

 private:
  struct Stamp {
    std::uint64_t revision{}, selection{}, session{};
    std::vector<core::Uuid> selected;
    core::Uuid board;
    bool whole{};
    // The clip whose source Edit Source shows; empty otherwise.
    core::Uuid source_clip;
    friend bool operator==(const Stamp&, const Stamp&) = default;
  };
  std::optional<Stamp> stamp_;
  std::uint64_t generation_{};
  std::vector<XsheetColumn> columns_;
};

// Moves `layer` to the place of `target` among their shared parent's children,
// keeping the Selection scope's layers selected.
core::ActionResult move_xsheet_column(core::EditorServices& editor, const core::Uuid& layer, const core::Uuid& target);

}  // namespace vecto::ui::windows
