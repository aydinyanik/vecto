#pragma once
#include "object_reference_picker.hpp"
#include "vecto/core/node_graph.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>

namespace vecto::ui::windows {
void paint_node_graph_reference_picker(QPainter&, QWidget&);
// The editor's height for `reference`: Mode and the object picker, plus the owner-relative path
// while the reference is relative.
[[nodiscard]] double node_graph_reference_height(const core::GraphObjectReference& reference);
// The editor's height for an FX source: the object picker and the line naming what the FX reads.
[[nodiscard]] double node_graph_fx_source_height();
// Shared reference editor, also used as a single unbound painting probe. Picking or dropping an
// object makes the reference absolute.
class NodeGraphReferenceControls final : public QWidget {
 public:
  explicit NodeGraphReferenceControls(QWidget* parent = nullptr);
  std::function<void(core::GraphObjectReference)> changed;
  std::function<QString(const core::Uuid&)> referenceName;
  ObjectReferenceSample sample;
  void refresh(const core::GraphObjectReference& reference);
  // An FX node's source setting (an FX source row, MAT-010b) instead of a graph reference: the
  // same picker, and under it a read-only line naming what the FX reads (`resolved`: the picked
  // source, or its fallback while empty, such as "Owner"). No Mode. Picks, drops and Clear go to
  // `sourceChanged`.
  void refreshSource(const QString& label, const std::optional<core::Uuid>& source, const QString& resolved);
  std::function<void(std::optional<core::Uuid>)> sourceChanged;
  [[nodiscard]] bool source() const noexcept { return source_; }
  void paintControl(QPainter&);
  QComboBox* mode{};
  ObjectReferencePicker* target{};
  QLineEdit* path{};
 protected:
  void resizeEvent(QResizeEvent*) override;
 private:
  void setSource(bool source);
  core::GraphObjectReference reference_;
  bool source_{};
};
}
