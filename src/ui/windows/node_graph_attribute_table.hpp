#pragma once
#include <QtWidgets/QWidget>
#include <memory>

class QLabel;
namespace vecto::core { struct GraphGeometry; }
namespace vecto::ui::windows {
class NodeGraphAttributeModel;
class NodeGraphAttributeTable final : public QWidget {
 public:
  explicit NodeGraphAttributeTable(QWidget* parent = nullptr);
  void setGeometry(const std::shared_ptr<const core::GraphGeometry>&);
 private:
  NodeGraphAttributeModel* model_{};
  QLabel* status_{};
};
} // namespace vecto::ui::windows
