#pragma once
#include <array>
#include "authored_field_presentation.hpp"
#include "node_graph_native_row.hpp"
#include "node_graph_profile_controls.hpp"
#include "node_graph_row_painter.hpp"
#include "node_graph_card_cache.hpp"
#include "node_graph_card_paint.hpp"
#include "node_graph_card_schema.hpp"
#include "node_graph_socket_rows.hpp"
#include "vecto/core/graph_effects.hpp"
#include <QtWidgets/QGraphicsObject>
#include <QtGui/QImage>
#include <QtGui/QRegion>

namespace vecto::ui::windows {
bool painted_native_card(core::PropertyGraphNodeKind kind);
// Borrowed only for refresh; rows retain validated indices, never document pointers.
struct NodeGraphCardSamples {
  const core::NodeGraphTag* graph{};
  core::Uuid owner;
  std::optional<bool>* owner_editable{};
};
class NodeGraphPaintedCard final : public QGraphicsObject {
 public:
  struct Row {
    core::NativeGraphProperty spec;
    std::optional<std::size_t> port;
    QRectF rect;
    std::vector<core::AnimationPropertyAddress> addresses;
    std::vector<std::pair<std::size_t, std::size_t>> sample_slots;
    std::optional<core::AnimationValue> value;
    ui::NumericFieldUnits units;
    AnimationFieldSurface::State animation{AnimationFieldSurface::State::none};
    bool visible{true}, enabled{}, mixed{}, graph_driven{}, node_fx{};
    // Shown as a row in On nodes mode; a compact card lists it in its summary instead.
    bool listed{};
    QString reference_name;
  };
  struct Observations {
    std::uint64_t row_samples{}, row_changes{}, row_rebinds{}, direct_samples{}, paints{}, cache_hits{}, cache_updates{}, full_redraws{}, row_paints{};
  } observations;
  NodeGraphPaintedCard(const core::PropertyGraphNode& node, QWidget& theme, NodeGraphRowPainter& painter,
      std::shared_ptr<NodeGraphCardCache> cache);
  ~NodeGraphPaintedCard() override;
  const core::PropertyGraphNode& node() const { return node_; }
  QString title() const;
  const std::vector<Row>& rows() const { return rows_; }
  const Row* rowAt(QPointF scene) const;
  const Row* row(std::string_view property) const;
  QRectF profileRect() const { return profile_rect_; }
  // A Gradient Ramp's stops (Material graphs): a gradient bar that opens the ramp editor.
  QRectF rampRect() const { return ramp_rect_; }
  NodeGraphProfileView profileView() const { return profile_view_; }
  void setProfileView(NodeGraphProfileView state, core::EditorServices& editor);
  QRectF boundingRect() const override;
  // Card bodies are whole grid cells (NodeGraphCanvas::gridSpacing): 220 wide,
  // and property target cards two cells wider at 330, plus the 8 px margins.
  double cardWidth() const { return core::graph_has_target(node_.kind) ? 346 : 236; }
  QRectF sceneBodyRect() const;
  std::optional<QRectF> inputFieldRect(std::size_t port) const;
  std::optional<QPointF> inputPosition(std::size_t port) const;
  std::optional<QPointF> outputPosition(std::string_view socket = {}) const;
  std::vector<std::string> outputSockets() const;
  const std::optional<NodeGraphSocketRows>& socketRows() const { return socket_rows_; }
  void setSocketRows(NodeGraphSocketRows rows);
  QString fieldHelp(const Row& row) const;
  void hoverConnection(std::optional<QPointF>);
  const NodeGraphPropertyView& propertyView() const { return property_view_; }
  const std::set<std::string>& connectedOutputs() const { return connected_outputs_; }
  void setPropertyView(NodeGraphPropertyView view);
  // A card in a Material graph: a Procedural Noise samples a Position socket (shader-graph.md 5.4).
  void setMaterialGraph(bool material);
  // Noise fold headers: toggles the group under a scene point; false when none is hit.
  bool toggleGroup(QPointF scene);
  void previewInput(std::optional<std::size_t> port);
  const std::map<std::string, std::optional<core::GraphValue>>& inspections() const { return inspections_; }
  bool fieldAt(QPointF local) const;
  QString inputType(std::size_t port) const;
  QString inputSocketType(std::size_t port) const;
  // Hover help for an FX Graph node's image input: its type and description; empty elsewhere.
  QString inputSocketHelp(std::size_t port) const;
  // Type plus the output socket's description, or empty when it has none.
  QString outputSocketHelp(std::string_view socket) const;
  QString outputType(std::string_view socket = {}) const;
  // Field sockets (procedural-materials.md, MAT-012): a card with Field-aware parameters
  // has Node and Fields tabs. `springFields` shows the Fields tab while a Field is dragged
  // over the card and returns to the chosen tab when it ends.
  bool hasFieldsTab() const { return (socket_rows_ && !socket_rows_->field_ports.empty()) || !field_sockets_.empty(); }
  // Node settings In Attributes (MAT-010): a geometry or value card shows its title, its
  // sockets (settings only while wired) and a one-line summary of its first settings.
  bool compact() const { return compact_; }
  QString summary() const;
  // A compact card's settings that a wire dropped on its body can drive: unwired settings with
  // a socket the card does not show (Noise and list cards).
  struct DrivableSetting final {
    std::size_t port{};
    QString label;
    QString help;
  };
  [[nodiscard]] std::vector<DrivableSetting> drivableSettings() const;
  NodeGraphCardTab tab() const;
  void setTab(NodeGraphCardTab tab);
  void springFields(bool active);
  bool springing() const { return spring_fields_; }
  std::optional<NodeGraphCardTab> tabAt(QPointF scene) const;
  QString tabHelp(QPointF scene) const;
  std::vector<std::size_t> fieldPorts() const;
  // Where a wire into `port` ends: its socket, or the header icon of the tab showing it.
  std::optional<QPointF> wirePosition(std::size_t port) const;
  // Every port a socket of the card may use, including Field sockets not yet added.
  std::size_t inputPortCount() const;
  bool setConnectedInputTypes(std::vector<QString> types);
  void setConnectedOutputs(std::set<std::string> outputs);
  void setInspection(std::optional<core::GraphValue> value, std::string_view socket = {});
  void refresh(const core::PropertyGraphNode& node, bool selected, double frame, double fps, QString diagnostic);
  void refreshValues(core::EditorServices& editor, const NodeGraphNativeRow::Addresses& addresses,
      const QString& address_key, NodeGraphCardSamples samples = {});
  void effectiveInputs(const core::PropertyGraphNode& effective);
  void invalidate();
  void setEditorProperty(std::string_view property);
  std::function<void()> geometryChanged;
 protected:
  void paint(QPainter*, const QStyleOptionGraphicsItem*, QWidget*) override;
 private:
  void layoutRows(const core::PropertyGraphNode& effective);
  void layoutTargetRows(const core::PropertyGraphNode& effective);
  void layoutNoiseRows(const core::PropertyGraphNode& effective);
  // An FX card's settings rows below `y` (MAT-010b); returns the y below them. `hidden` on the
  // Fields tab.
  double layoutFxRows(double y, bool hidden);
  // A Primitive card's Fields tab: its Field sockets in setting order, no setting rows.
  void layoutFieldSockets();
  const core::GraphFxFieldSocket* fieldSocket(std::size_t port) const;
  void drawNoiseRow(QPainter& painter, const Row& row);
  void drawDataCellRow(QPainter& painter, const Row& row);
  void damage(QRectF rect);
  void draw(QPainter& painter, QRectF exposed);
  void drawRow(QPainter& painter, const Row& row);
  void drawProfile(QPainter& painter);
  QRectF profile_rect_;
  QRectF ramp_rect_;
  void drawRamp(QPainter&);
  NodeGraphProfileView profile_view_;
  std::string editor_property_;
  std::vector<NodeGraphProfilePresentation> profiles_;
  std::vector<AnimationFieldSurface::State> profile_animation_;
  std::vector<std::vector<core::AnimationPropertyAddress>> profile_addresses_;
  NodeGraphRowPainter& row_painter_;
  core::PropertyGraphNode node_;
  std::optional<core::PropertyGraphNodeKind> layout_kind_;
  std::vector<core::AnimationValue> layout_values_;
  std::vector<std::optional<core::Uuid>> layout_inputs_;
  core::ScalarNoiseSettings layout_noise_;
  std::vector<std::pair<std::string, QRectF>> noise_groups_;
  QWidget& theme_;
  std::vector<Row> rows_;
  std::vector<QRectF> input_rects_;
  std::optional<NodeGraphSocketRows> socket_rows_;
  // A Primitive card's Field sockets (MAT-012b), shown on its Fields tab; socket cards keep
  // theirs in socket_rows_.
  std::vector<core::GraphFxFieldSocket> field_sockets_;
  std::vector<QRectF> output_rects_;
  NodeGraphPropertyView property_view_;
  QString reference_name_;
  std::array<QString, 3> data_texts_;  // A Data Table's Source, Column and Key Column names.
  std::map<std::string, std::optional<core::GraphValue>> inspections_;
  std::vector<QString> input_types_;
  std::set<std::string> connected_outputs_;
  std::optional<core::GraphValue> inspection_;
  QString diagnostic_, address_key_, theme_key_, inspection_text_{"Output"};
  std::uint64_t binding_revision_{};
  double height_{80};
  double frame_{}, fps_{60};
  bool selected_{};
  NodeGraphCardTab tab_{NodeGraphCardTab::node};
  bool spring_fields_{};
  bool compact_{};
  bool material_graph_{};
  // The first input label shares the row of the output socket and its readout.
  bool output_row_shared_{};
  std::shared_ptr<NodeGraphCardCache> cache_;
  QRegion dirty_;
  double cache_scale_{};
};
}
