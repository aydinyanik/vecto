#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QMenu>
#include <functional>
#include <memory>

namespace vecto::ui::windows {
using EffectMenuPreview = std::function<void(std::optional<core::EffectType>)>;

EffectMenuPreview effect_menu_preview(core::EditorServices& editor,
    std::function<core::ActionResult(core::EffectType)> begin, std::function<void()> repaint);

// One reversible action preview across a popup's nested menus and search results.
// Hover changes are coalesced and applied once the menus have handled the input event,
// because Qt can emit several hovered signals for one mouse move (see hover()).
class MenuHoverPreview final : public QObject {
 public:
  MenuHoverPreview(QMenu* root, std::function<void(QAction*)> preview);
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  void hover(QAction* action);
  void apply(QAction* action);
  void clear();
  QMenu* root_;
  std::function<void(QAction*)> preview_;
  QPointer<QAction> current_;
  QPointer<QAction> pending_;
  bool apply_scheduled_ = false;
};
}  // namespace vecto::ui::windows
