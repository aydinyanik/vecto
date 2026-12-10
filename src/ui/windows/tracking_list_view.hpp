#pragma once
#include <QtWidgets/QTreeView>
#include <functional>
namespace vecto::ui::windows {
// The Tracks list view: virtual uniform rows, extended selection and the list keyboard
// (arrows/Shift range, Enter/F2 rename, Space enabled, Delete, G go to problem, menu key,
// Escape clears). The Enabled cells show the shared animation field states (orange border:
// animated; muted fill: key on this frame; dashed: animation track disabled).
// The list is not a typing context: focus follows the pointer like other panels, and it
// claims its own keys only while it has keyboard focus. A drag that starts on an already
// selected row carries every selected track (into the node graph or onto a track picker); a
// drag from an unselected row drag-selects rows as usual.
class TrackingListView final : public QTreeView {
 public:
  explicit TrackingListView(QWidget* parent = nullptr);
  ~TrackingListView() override;
  std::function<void()> toggle_enabled, erase, rename, clear_selection, go_to_problem;
  // Alt-click on an Enabled cell keys that row's Enabled at the playhead (the shared field gesture).
  std::function<void(int row)> key_enabled;
  std::function<void(QPoint global)> context_menu;
  // Whether this unmodified key is one the focused list handles itself.
  [[nodiscard]] static bool list_key(const QKeyEvent&);
 protected:
  void focusInEvent(QFocusEvent*) override;
  void focusOutEvent(QFocusEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
 private:
  class KeyClaim;
  KeyClaim* claim_{};
  bool claiming_{};
  void claim(bool);
};
}
