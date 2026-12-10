#pragma once
#include "vecto/core/semantic_selection.hpp"
#include <QtWidgets/QFrame>
#include <functional>

class QLabel;
class QPushButton;
class QVBoxLayout;
namespace vecto_desktop {
class SemanticSelectionBar final : public QFrame {
 public:
  SemanticSelectionBar(const vecto::core::Document&, vecto::core::SemanticSelectionQuery, QWidget* parent);
  [[nodiscard]] const vecto::core::SemanticSelectionQuery& query() const { return query_; }
  void set_result(std::size_t count, bool needs_reference, const QString& reference_name);
  void set_reference(const vecto::core::Uuid&);
  std::function<void()> changed, accept, cancel, pick_reference;
 private:
  void rebuild_conditions();
  void notify();
  const vecto::core::Document& document_;
  vecto::core::SemanticSelectionQuery query_;
  std::vector<vecto::core::Uuid> primary_reference_;
  QVBoxLayout* rows_{};
  QLabel* count_{};
  QLabel* reference_{};
  QPushButton* accept_{};
};
} // namespace vecto_desktop
