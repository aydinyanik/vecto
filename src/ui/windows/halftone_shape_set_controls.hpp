#pragma once
#include "vecto/core/document_primitives.hpp"
#include <QtCore/QPointer>
#include <functional>
#include <vector>

class QLabel;
class QVBoxLayout;
class QWidget;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {
// The Halftone FX Shape Set: an ordered list of vector objects used as marks. One
// shared object reference picker per entry (replace by drop, canvas or Object
// Manager pick), with Move Up and Remove buttons, plus an empty picker that appends
// a shape. Rows show the first selected FX's list; each edit is applied to every
// selected FX's own list by object identity, as one undo step. The list is
// structural (not keyable). Not a widget: it builds shared controls into `widget()`
// and rebuilds the rows only when the shown list changes.
class HalftoneShapeSetControls final {
 public:
  using Shapes = std::vector<core::Uuid>;
  // Maps one FX's current list to its edited list.
  using Edit = std::function<Shapes(Shapes)>;
  HalftoneShapeSetControls(core::EditorServices&, std::function<void(const Edit&)> apply, QWidget* parent);
  [[nodiscard]] QWidget* widget() const noexcept { return root_; }
  void refresh(const Shapes& first, bool mixed);

 private:
  void rebuild(const Shapes&);
  void add_row(const core::Uuid& shape, std::size_t index);

  core::EditorServices& editor_;
  std::function<void(const Edit&)> apply_;
  QWidget* root_{};
  QLabel* caption_{};
  QPointer<QWidget> rows_;
  QVBoxLayout* rows_layout_{};
  Shapes shown_;
  bool built_{};
};
} // namespace vecto::ui::windows
