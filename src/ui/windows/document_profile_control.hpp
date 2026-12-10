#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QPushButton>

#include <functional>
#include <utility>

namespace vecto::ui::windows {

// Document-wide editing profile. Choosing another profile asks how existing colors
// follow, using the same undoable commands as Edit > Convert/Assign/Document Color Profile.
class DocumentProfileControl final : public QComboBox {
 public:
  DocumentProfileControl(core::EditorServices& editor, std::function<void(const core::ActionResult&)> applied,
                         QWidget* parent = nullptr);

  void refresh();

 private:
  static QString label(core::ColorProfile profile);

  core::EditorServices& editor_;
  std::function<void(const core::ActionResult&)> applied_;
};

}  // namespace vecto::ui::windows
