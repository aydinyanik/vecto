#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtCore/QObject>
#include <QtCore/QPoint>

#include <functional>
#include <optional>

class QWidget;

namespace vecto::ui::windows {

// The Fill or Stroke entry a Mask drop addresses: the masked owner and its entry.
struct MaskDropEntry final {
  core::Uuid owner;
  core::Uuid entry;
};

// Accepts a Mask dragged from the Object Manager onto `watched` and aims it at the
// Fill or Stroke `resolve` names for the drop position. The selection is kept, so
// the object shown stays selected. Plain drop moves, Alt copies, Ctrl+Alt links.
class MaskDropTarget final : public QObject {
 public:
  using Resolve = std::function<std::optional<MaskDropEntry>(QPoint)>;
  MaskDropTarget(core::EditorServices& editor, QWidget* watched, Resolve resolve, std::function<void()> changed,
                 std::function<void(QString)> failed);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  core::EditorServices& editor_;
  Resolve resolve_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
};

// Whether Masks are aimed at `entry` of `owner` (Fill and Stroke badges).
[[nodiscard]] bool entry_masked(const core::Document& document, const core::Uuid& owner, const core::Uuid& entry);

}  // namespace vecto::ui::windows
