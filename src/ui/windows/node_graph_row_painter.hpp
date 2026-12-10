#pragma once
#include "node_graph_native_row.hpp"
#include "node_graph_profile_painter.hpp"
#include "node_graph_reference_controls.hpp"
#include "node_graph_property_controls.hpp"
#include "track_constraint_controls.hpp"
#include "../numeric_field_paint.hpp"
#include <memory>

namespace vecto::ui::windows {
struct NodeGraphFxRow;
class NodeGraphRowPainter {
 public:
  explicit NodeGraphRowPainter(QWidget& theme);
  ~NodeGraphRowPainter();
  void invalidateTheme() { theme_dirty_ = true; }
  void paintLabel(QPainter&, QRectF, const QString&);
   QRect paint(QPainter&, QRect, const core::NativeGraphProperty&, const core::AnimationValue&, bool enabled, bool mixed, bool node_fx, ui::NumericFieldUnits units);
  int profileHeight(core::PropertyGraphNodeKind);
  QRectF paintProfileChrome(QPainter&, QRect, core::PropertyGraphNodeKind, int tab, const std::vector<bool>& used);
  void paintReference(QPainter&, QRect, const core::GraphObjectReference&, const QString& name);
  // An FX source row (MAT-010b): the reference editor in its FX source form.
  void paintFxSource(QPainter&, QRect, const NodeGraphFxRow&);
  void paintTrack(QPainter&, QRect, const std::optional<core::TrackRef>&, const QString& name);
  QRect paintObjectReference(QPainter&, QRect, const QString& label, const std::optional<core::Uuid>&, const QString& name, bool enabled, bool mixed);
  NodeGraphPropertyControls& propertyProbe(const core::PropertyGraphNode&, const std::set<std::string>&, const NodeGraphPropertyView&, int width,
      const std::vector<core::GraphWriteProperty>&);
 private:
   void refreshTheme();
   QRect layoutField(QWidget&, const QString&, QSize, bool caption);
  class Combo;
  class Text;
  ui::NumericFieldPainter numeric_;
   NodeGraphProfilePainter profiles_;
   std::unique_ptr<QWidget> row_;
   QHBoxLayout* layout_{};
   QWidget* active_field_{};
   bool caption_visible_{};
  std::unique_ptr<Combo> combo_;
  std::unique_ptr<MixedStateCheckBox> boolean_;
  std::unique_ptr<QLabel> label_;
  std::unique_ptr<Text> text_;
  std::unique_ptr<CompactAppearanceColorControl> color_;
  std::unique_ptr<NodeGraphReferenceControls> references_;
  std::unique_ptr<NodeGraphPropertyControls> properties_;
  std::unique_ptr<TrackReferencePicker> track_;
  QString track_name_;
  std::unique_ptr<ObjectReferencePicker> object_;
  QString object_name_;
  bool theme_dirty_{true};
  bool layout_dirty_{true};
  QString layout_label_;
  QSize layout_size_;
  qreal layout_dpr_{};
  std::string combo_id_, combo_choices_;
  QStringList combo_values_;
};
}
