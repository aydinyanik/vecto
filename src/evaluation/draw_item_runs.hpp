#pragma once
#include "vecto/core/evaluator.hpp"

#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

// True when the item holds no world-space data beyond what translate_draw_item
// moves, so translating its parent may translate the item directly.
[[nodiscard]] bool translatable_draw_item(const DrawItem& item) noexcept;
// True for node kinds whose evaluation reads only the node's own intent and
// its subtree, never world positions or other nodes. The caller still checks
// evaluator-held inputs (physics deformation, node-graph geometry).
[[nodiscard]] bool translatable_node(const Document& document, const Uuid& node);
// Moves an item as if it had been evaluated under a parent translated by `offset`.
void translate_draw_item(DrawItem& item, Point offset);
// Moves a manipulation proxy and its modifier frames likewise.
void translate_proxy(ManipulationProxy& proxy, Point offset);
// The world-space translation that maps `from` onto `to`, when that is all
// that differs between them.
[[nodiscard]] std::optional<Point> translation_between(AffineTransform from,
                                                      AffineTransform to) noexcept;

// Appends copies of the items of `runs`, each moved by its run's offset plus `offset`.
void copy_draw_items(std::span<const DrawItemRun> runs, Point offset, std::vector<DrawItem>& target);

// The items of an evaluated branch as an ordered list of shared runs. A parent
// that does not change its children's items concatenates their runs, so items
// are copied only when a consumer edits them or when the scene is published.
class DrawItemRuns final {
 public:
  DrawItemRuns() = default;
  explicit DrawItemRuns(std::vector<DrawItem> items);
  explicit DrawItemRuns(std::vector<DrawItemRun> runs) : runs_(std::move(runs)) {}

  [[nodiscard]] bool empty() const noexcept;
  [[nodiscard]] std::size_t size() const noexcept;
  [[nodiscard]] const std::vector<DrawItemRun>& runs() const noexcept { return runs_; }
  void append(DrawItemRuns other);
  [[nodiscard]] DrawItemRuns translated(Point offset) const;
  // The items, offsets applied, in one unshared run that may be edited in place.
  [[nodiscard]] std::vector<DrawItem>& edit();
  // Appends the items, offsets applied; unshared runs are moved, not copied.
  void move_into(std::vector<DrawItem>& target) &&;
  [[nodiscard]] std::vector<DrawItem> take() &&;
  // Visits each item with the offset its readers must apply.
  template <class Visit> void for_each(Visit&& visit) const {
    for (const auto& run : runs_)
      for (const auto& item : run.items.view()) visit(item, run.offset);
  }

 private:
  std::vector<DrawItemRun> runs_;
};

}  // namespace vecto::core
