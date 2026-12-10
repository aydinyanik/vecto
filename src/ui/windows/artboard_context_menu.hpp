#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "ui_icons.hpp"

#include <QtGui/QAction>
#include "product_dialog.hpp"
#include <QtWidgets/QMenu>

#include <functional>
#include <optional>

namespace vecto::ui::windows {

class ArtboardContextMenu final {
 public:
  ArtboardContextMenu(core::EditorServices& editor, std::function<void()> changed,
                      std::function<void(QString)> failed, QWidget* parent);

  void show(const core::Uuid& id, QPoint global_position);

 private:
  struct Snapshot final { core::Uuid source; };

  static Snapshot snapshot(const core::ArtboardIntent& board);

  void paste_snapshot(const Snapshot& source);

  void rename_board(const core::Uuid& id, const QString& current);

  void apply(const core::ActionResult& result);

  void fail(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QWidget* parent_{};
  std::optional<Snapshot> copied_;
};

}  // namespace vecto::ui::windows
