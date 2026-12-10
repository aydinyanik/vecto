#pragma once
#include "vecto/core/node_graph.hpp"
#include "../numeric_field_factory.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <functional>

namespace vecto::ui::windows {
class NodeGraphAttributeTable;
// The desktop supplies its native Skia canvas; graph controls stay renderer-free.
class NodeGraphViewer final : public QWidget {
 public:
  explicit NodeGraphViewer(QWidget* parent = nullptr);
  std::function<void()> iterationChanged;
  [[nodiscard]] std::int64_t iteration() const;
  [[nodiscard]] bool hasLoopPreview() const;
  void setRenderer(QWidget* canvas, std::function<void(const std::optional<core::GraphValue>&)> render);
  void refresh(const std::optional<core::NodeGraphRef>& ref, const core::NodeGraphTag* graph,
      const core::GraphEvaluation& evaluation);
 private:
  QVBoxLayout* layout_{};
  QLabel *title_{}, *message_{};
  QWidget* canvas_{};
  std::optional<core::GraphValue> value_;
  std::function<void(const std::optional<core::GraphValue>&)> render_;
  bool renderable_{};
  ui::NumericField* iteration_{};
  bool loop_preview_{};
  NodeGraphAttributeTable* attributes_{};
};
} // namespace vecto::ui::windows
