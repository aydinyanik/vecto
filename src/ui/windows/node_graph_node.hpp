#pragma once
#include <QCompleter>
#include "../numeric_field_factory.hpp"
#include "ui_theme.hpp"
#include "mixed_value_widgets.hpp"
#include "node_graph_property_controls.hpp"
#include "node_graph_port_types.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include <QtGui/QPainterPath>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtGui/QImage>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class NodeGraphReferenceControls;
class AnimationKeyButton;

// A retained QWidget card lets the graph use the real authored controls, including
// their text input, scrub, reset and animation behavior, at every canvas zoom.
class NodeGraphNode final : public QWidget {
 public:
  static constexpr double cardWidth = 220, margin = 8;
  explicit NodeGraphNode(const core::PropertyGraphNode& node);
  const core::PropertyGraphNode& node() const;
  const auto& fields() const { return fields_; }
  std::array<AnimationKeyButton*, 5> animation{};
  std::array<MixedStateCheckBox*, 3> booleans{};
  std::array<AnimationKeyButton*, 3> booleanAnimation{};
  std::array<QLineEdit*, 5> strings{};
  std::array<AnimationKeyButton*, 5> stringAnimation{};
  QComboBox* enumField{};
  AnimationKeyButton* enumAnimation{};
  QComboBox* modeField{};
  QComboBox* directionField{};
  AnimationKeyButton* directionAnimation{};
  AnimationKeyButton* modeAnimation{};
  std::function<void()> refreshNoise, refreshVector, geometryChanged;
  std::function<void(const core::PropertyGraphNode&)> refreshPrimitive;
   std::function<std::optional<QRectF>(std::size_t)> noiseInputRect;
   std::function<std::optional<QRectF>(std::string_view)> groupOutputRect;
   std::vector<core::GraphSocketDefinition> groupInputs, groupOutputs;
  std::function<void(std::optional<QPointF>)> connectionHover;
  std::function<void(std::optional<std::size_t>)> previewInput;
  void setNoiseControls(QWidget* controls);
  // An Image Texture's file as a picture under its settings (authored pixels, never themed);
  // a null image shows none. Needs the card's settings controls (setNoiseControls).
  void setThumbnail(QImage image);
  // In a Material graph a Sample Field reads one Position socket (shader-graph.md 5.6) instead of
  // its 2D Sample, Member and Random inputs.
  void setMaterialGraph(bool material);
  void resizeNoise();
  void hoverConnection(std::optional<QPointF> scene_point);
  bool acceptsConnection(std::size_t port, const NodeGraphNode& source, std::string_view socket = {}) const;
  QString outputType(std::string_view socket = {}) const;
  QString inputType(std::size_t port) const;
  QString inputSocketType(std::size_t port) const;
  bool setConnectedInputTypes(std::vector<QString> types);
  QRectF sceneBodyRect() const;
  QPointF outputPosition() const;
  std::vector<std::string> outputSockets() const;
  std::optional<QPointF> outputPosition(std::string_view socket) const;
  void setConnectedOutputs(std::set<std::string> outputs);
  std::optional<QPointF> inputPosition(std::size_t port) const;
  std::optional<QRectF> inputFieldRect(std::size_t port) const;
  std::function<void(core::GraphObjectReference)> referenceChanged;
  std::function<QString(const core::Uuid&)> referenceName;
  void refreshReference(const core::Document& doc, const core::Uuid& owner);
  // Track Sample cards: a track picker (tracking_field_link.cpp) replaces the object reference
  // controls; `refresh` shows the node's track whenever the card refreshes its reference.
  void setTrackControls(QWidget* controls, std::function<void(const core::PropertyGraphNode&)> refresh);
  void setInspection(std::optional<core::GraphValue> value, std::string_view socket = {});
  static int modeOffset(core::PropertyGraphNodeKind kind);
  static int inputOffset(core::PropertyGraphNodeKind kind);
  static int outputsTop(core::PropertyGraphNodeKind kind);
  static double bodyHeight(core::PropertyGraphNodeKind kind);
  static QRectF bodyRect(const core::PropertyGraphNode& node);
  static QPointF output(const core::PropertyGraphNode& node);
  static QPointF input(const core::PropertyGraphNode& node, std::size_t port);
  bool fieldAt(QPointF point) const;
  void refresh(const core::PropertyGraphNode& node, bool selected, double frame, double fps, QString diagnostic);
 protected:
  bool eventFilter(QObject* object, QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void paintEvent(QPaintEvent*) override;
 private:
  QWidget* noise_controls_{};
  QLabel* thumbnail_{};
  qint64 thumbnail_key_{};
  NodeGraphReferenceControls* references_{};
  NodeGraphPropertyControls* property_controls_{};
  std::vector<core::GraphWriteProperty> property_specs_;
  std::set<std::string> connected_outputs_;
  std::vector<QString> connected_input_types_;
  static void syncItems(QComboBox* combo, const std::vector<std::pair<QString, QString>>& items);
  void createReferenceControls();
  core::PropertyGraphNode node_;
  std::array<ui::NumericField*, 5> fields_{};
  QComboBox* mode_{}; ObjectReferencePicker* target_{}; QLineEdit* path_{};
  std::vector<QWidget*> reference_controls_;
  std::function<void(const core::PropertyGraphNode&)> track_refresh_;
  std::optional<core::GraphValue> inspected_;
  QString diagnostic_;
  QString property_type_{"Value"};
  double frame_{}, fps_{30};
  bool selected_{};
  bool material_graph_{};
};
} // namespace vecto::ui::windows
