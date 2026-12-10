#pragma once

#include <QtCore/QObject>

namespace vecto::core {
struct PropertyGraphNode;
}

namespace vecto::ui::windows {

// Where node settings are shown (procedural-materials.md §6.4, MAT-010). In Attributes
// keeps cards compact and shows a selected node's settings in Attributes; On nodes paints
// geometry and value node settings as card rows. An application preference
// (Settings › Node Graphs), never document state.
enum class NodeSettingsDisplay { in_attributes, on_nodes };

// Lives under QApplication; `changed` updates open graphs live.
class NodeGraphPreferences final : public QObject {
  Q_OBJECT
 public:
  explicit NodeGraphPreferences(QObject* parent);
  [[nodiscard]] NodeSettingsDisplay settings_display() const noexcept { return display_; }
  // Saves the preference; false when the settings file is not writable.
  bool set_settings_display(NodeSettingsDisplay display);
  // Uses `display` for this run without saving it (tests and capture harnesses).
  void use_settings_display(NodeSettingsDisplay display);
  // Dragged nodes snap their top-left corner to the canvas grid (on by default).
  [[nodiscard]] bool snap_to_grid() const noexcept { return snap_to_grid_; }
  // Saves the preference; false when the settings file is not writable.
  bool set_snap_to_grid(bool snap);
  // Uses `snap` for this run without saving it (tests and capture harnesses).
  void use_snap_to_grid(bool snap);
 signals:
  void changed();
  // Separate from `changed`: toggling snapping never relayouts cards.
  void snapToGridChanged(bool snap);
 private:
  NodeSettingsDisplay display_{NodeSettingsDisplay::in_attributes};
  bool snap_to_grid_{true};
};

NodeGraphPreferences& node_graph_preferences();
[[nodiscard]] NodeSettingsDisplay node_settings_display();
// True while node settings are shown in Attributes instead of on cards.
[[nodiscard]] inline bool node_settings_in_attributes() {
  return node_settings_display() == NodeSettingsDisplay::in_attributes;
}
// The one per-card decision (MAT-010c): whether `node`'s card shows its setting rows. On
// nodes every card does; In Attributes only a card whose "Show Settings on Card" is on.
[[nodiscard]] bool node_card_shows_settings(const core::PropertyGraphNode& node);

}  // namespace vecto::ui::windows
