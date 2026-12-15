#pragma once

#include "vecto/core/document_value_types.hpp"
#include <QtCore/QObject>
#include <ranges>
#include <span>

namespace vecto::ui::windows {
class HierarchyTree;
enum class HierarchyFlow { top_down, bottom_up };

// Application-owned preference, never document state. Lives under QApplication.
class ObjectManagerFlowPreferences final : public QObject {
  Q_OBJECT
 public:
  explicit ObjectManagerFlowPreferences(QObject* parent);
  [[nodiscard]] HierarchyFlow flow() const noexcept { return flow_; }
  bool set_flow(HierarchyFlow flow);
 signals:
  void changed();
 private:
  HierarchyFlow flow_{HierarchyFlow::bottom_up};
};

ObjectManagerFlowPreferences& object_manager_flow_preferences();
[[nodiscard]] HierarchyFlow hierarchy_flow();
[[nodiscard]] std::size_t hierarchy_drop_index(std::size_t sibling, bool above);
[[nodiscard]] std::size_t hierarchy_empty_drop_index(std::size_t count);
void bind_hierarchy_flow(HierarchyTree& tree);

// A non-owning view: no copies of a sibling list in the OM/Timeline walks.
inline auto display_siblings(std::span<const core::Uuid> siblings) {
  return std::views::iota(std::size_t{0}, siblings.size()) |
      std::views::transform([siblings, reversed = hierarchy_flow() == HierarchyFlow::bottom_up](std::size_t i) -> const core::Uuid& {
        return siblings[reversed ? siblings.size() - 1 - i : i];
      });
}
}  // namespace vecto::ui::windows
