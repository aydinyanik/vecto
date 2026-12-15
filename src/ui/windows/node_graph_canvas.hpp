#pragma once
#include "latest_pointer_frame_coalescer.hpp"
#include <QtCore/QStringList>
#include "node_graph_node.hpp"
#include "node_graph_card.hpp"
#include "node_graph_card_editor.hpp"
#include "object_reference_picker.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QGraphicsView>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QApplication>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QToolTip>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QWheelEvent>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QHelpEvent>
#include <QtGui/QPainterPathStroker>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <unordered_map>

namespace vecto::ui::windows {
struct GraphSocket final {
  core::Uuid node;
  std::size_t port{};
  friend bool operator==(const GraphSocket&, const GraphSocket&) = default;
};
struct GraphOutput final {
  core::Uuid node;
  std::string socket;
  GraphOutput(core::Uuid id, std::string port = {});
  friend bool operator==(const GraphOutput&, const GraphOutput&) = default;
};
struct GraphConnectionEdit final { GraphSocket input; std::optional<GraphOutput> source; };
struct GraphInsertion final {
  GraphSocket input, target;
  GraphOutput source;
  friend bool operator==(const GraphInsertion&, const GraphInsertion&) = default;
};

class NodeGraphCanvas final : public QGraphicsView {
 public:
  explicit NodeGraphCanvas(QWidget* parent = nullptr);
  QWidget* activateNativeField(const core::Uuid& id, std::string_view property, bool focus = true);
  std::function<void()> selectionChanged, deleteSelection, addNodeRequested, cutRequested, copyRequested, pasteRequested, duplicateRequested, renameRequested;
  std::function<void(const core::Uuid&, QPoint, core::Point)> contextMenuRequested;
  std::function<void(const GraphOutput&)> viewerRequested;
  std::function<void()> groupRequested, ungroupRequested, parentGroupRequested;
  std::function<void(const core::Uuid&)> enterGroupRequested;
  // Double-click on empty canvas space; frames everything when unset.
  std::function<void()> emptyDoubleClicked;
  std::function<void(std::optional<GraphSocket>, std::optional<GraphOutput>, QPoint, core::Point)> connectionNodeRequested;
  std::function<void(std::optional<GraphSocket>, std::optional<GraphOutput>)> interfaceSocketRequested;
  // A value wire dropped on a node's body (not on a socket): the panel offers that node's
  // parameters to drive. Unset outside FX Graphs.
  std::function<void(const GraphOutput&, const core::Uuid& node, QPoint)> parameterDropRequested;
  std::function<void(std::optional<GraphSocket>, std::optional<GraphOutput>, QPoint)> socketContextMenuRequested;
  std::function<void(NodeGraphNode*)> nodeCreated;
  std::function<NodeGraphSocketRows(const core::PropertyGraphNode&)> socketRows;
  // The picture an Image Texture card shows of its file; unset or null shows none.
  std::function<QImage(const core::PropertyGraphNode&)> textureThumbnail;
  std::function<void(const core::Uuid&, int)> schemaPropertyChanged;
  // An image structure row changed (node_graph_image_structure_row): an Image Output's
  // Interpretation, Main or Precision, or an image source's Interpretation.
  std::function<void(const core::Uuid&, const std::string&, int)> imageOutputChanged;
  // A Rasterize Attribute node's attribute name changed on its card (structure, never keyed).
  std::function<void(const core::Uuid&, const std::string&)> attributeNameChanged;
  std::function<void(const core::Uuid&, core::GraphObjectReference)> referenceChanged;
  // Field/Effector List items: add from the card's add row, the header menu, and header drag reorder.
  std::function<void(const core::Uuid& node, QPoint)> listAddRequested;
  std::function<void(const core::Uuid& node, const core::Uuid& item, QPoint)> listItemMenuRequested;
  std::function<void(const core::Uuid& node, const core::Uuid& item, std::size_t index)> listItemMoved;
  std::function<QWidget*(const core::Uuid&)> trackEditor, noiseRemapEditor, rampEditor;
  // A Data Table card's Source, Column and Key Column editor (DataCellFields).
  std::function<QWidget*(const core::Uuid&)> dataEditor;
  std::function<core::ActionResult(const core::Uuid&, const core::ScalarNoiseProperties&)> noiseEdit;
  std::function<void(const std::vector<core::PropertyGraphNode>&, const std::vector<GraphConnectionEdit>&)> nodesDropped;
  std::function<void(const std::vector<core::Uuid>&, core::Point, bool)> nodesDuplicated;
  std::function<void(const std::vector<GraphConnectionEdit>&)> connectionsChanged;
  std::function<bool(const core::Uuid&)> canDropObject;
  std::function<void(const core::Uuid&, core::Point, QPoint)> objectDropped;
  // Image files from the file manager (Material graphs): local PNG and JPEG paths and the
  // drop point in graph space.
  std::function<bool()> canDropFiles;
  std::function<void(const QStringList&, core::Point)> filesDropped;
  std::function<bool(const OwnerTagDrag&)> canDropTag;
  std::function<void(const OwnerTagDrag&, core::Point)> tagDropped;
  // Field drags onto FX cards (procedural-materials.md, MAT-012). A dragged Field node, Field
  // wire or Object Manager Field shows a card's Fields tab while over it. Dropped on a Field
  // socket it wires there; on the card elsewhere, `port` is empty and the panel offers the
  // card's Field sockets. `move` says whether the dragged node goes beside the card.
  std::function<bool(const core::Uuid&)> isFieldObject;
  std::function<void(const core::Uuid& field, const core::Uuid& node, std::optional<std::size_t> port, QPoint)> fieldObjectDropped;
  std::function<void(const GraphOutput&, const core::Uuid& node, bool move, QPoint)> fieldSocketRequested;
  // Where Field source `source` goes so it sits left of `node`, beside its Field socket `port`.
  core::Point fieldSourcePlacement(const core::Uuid& source, const core::Uuid& node, std::optional<std::size_t> port) const;
  const std::vector<core::Uuid>& selectedNodes() const;
  NodeGraphNode* nodeWidget(const core::Uuid& id) const;
  NodeGraphCard* nodeCard(const core::Uuid& id) const;
  void configureNativeEditor(core::EditorServices& editor,
      std::function<NodeGraphNativeRow::Addresses(const core::Uuid&)> addresses,
      std::function<void()> changed, std::function<void(QString)> failed);
  NodeGraphCardEditor* nativeEditor() const { return native_editor_; }
  void selectNode(core::Uuid id);
  void selectNodes(std::vector<core::Uuid> ids);
  void setDiagnostics(std::vector<core::GraphDiagnostic> diagnostics);
  // Background grid spacing in scene units: a regular card body is four cells
  // wide and a property target card six (node_graph_painted_card.hpp).
  static constexpr double gridSpacing = 55;
  void setGraph(const core::NodeGraphTag* graph, double frame, double fps);
  void frameAll(bool selected_only = false);
  // Auto Arrange (node_graph_arrange.hpp) of the selected nodes or every node at this
  // level, sized by their cards and on the grid while Snap to Grid is on. It commits like
  // a node drag (nodesDropped): one undo step that only moves nodes.
  void arrangeNodes();
  core::Point insertionPosition() const;
  QPointF connectionPreviewEndpoint() const;
  const std::optional<GraphInsertion>& insertionPreview() const;
 protected:
  bool event(QEvent* event) override;
  bool viewportEvent(QEvent* event) override;
  void scrollContentsBy(int dx, int dy) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  bool acceptsDrop(const QMimeData* mime) const;
  void drawBackground(QPainter* p, const QRectF& exposed) override;
  void drawForeground(QPainter* p, const QRectF&) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void keyReleaseEvent(QKeyEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  void showEvent(QShowEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  private:
  friend class NodeGraphCanvasCards;
  void applyPointer(QPointF position);
  // Leaves one grid cell on both sides of a node dropped onto a wire: the node
  // moves clear of the wire's source, and the receiver and its downstream
  // nodes move right.
  void makeRoomForInsertion(const GraphInsertion& insertion);
  // Returns whether the dragged nodes moved; a snapped drag often stays put.
  bool updateDrag(QPointF position);
  void extractSelection();
  void restoreGroups();
  void setInsertion(std::optional<GraphInsertion> insertion);
  void updateInsertion();
  QRectF bodyRect(const core::PropertyGraphNode& node) const;
  std::optional<QPointF> outputPosition(const core::PropertyGraphNode& node, std::string_view socket = {}) const;
  std::optional<QPointF> inputPosition(const core::PropertyGraphNode& node, std::size_t port) const;
  NodeGraphCard* interfaceDropTarget() const;
  void raiseCard(NodeGraphCard* card);
  void updateCardStacking();
  NodeGraphCard* cardAt(QPointF point) const;
  bool popupActive() const;
  bool listPress(NodeGraphCard& card, const QMouseEvent& event);
  bool listRelease(const QMouseEvent& event);
  bool listItemMenu(NodeGraphCard& card, QPointF at, QPoint global);
  QString listRowHelp(QPointF at) const;
  bool isSelected(const core::Uuid& id) const;
  std::optional<GraphSocket> inputAt(QPointF at, double radius = 11, std::optional<core::Uuid> exclude = {}, bool fields = false) const;
  std::optional<GraphOutput> outputAt(QPointF at, double radius = 11, std::optional<core::Uuid> exclude = {}) const;
  std::optional<GraphConnectionEdit> wireAt(QPointF point) const;
  void resetView();
  void repaintCanvas();
  void selectionUpdated();
  void syncCards();
  void recoverCardVisibility();
  static QPainterPath wirePath(QPointF a, QPointF b);
  static void drawWire(QPainter& p, QPointF a, QPointF b, QColor color, bool dashed = false);
  void cancelGesture();
  void beginPan(QPointF position);
  void endPan(QPointF position);
  [[nodiscard]] bool tabletPan(QEvent* event);
  [[nodiscard]] bool notePanMotion(const QMouseEvent& event);
  static std::optional<GraphOutput> sourceOf(const core::PropertyGraphNode& node, std::size_t port);
  // Field drags (node_graph_canvas_fields.cpp, MAT-012).
  NodeGraphCard* fieldCardAt(QPointF at, const core::Uuid& exclude = {}) const;
  std::optional<std::size_t> fieldSocketAt(const NodeGraphCard& card, QPointF at) const;
  void springFieldCard(const NodeGraphCard* card);
  std::optional<GraphOutput> fieldOutput(const core::Uuid& node) const;
  // The one dragged node with a Field output, while a node drag moves it.
  std::optional<GraphOutput> draggedField() const;
  // A node drag or Field wire released over a card's Fields tab: true when it was handled.
  bool dropDraggedField(const GraphOutput& source, bool move, QPoint global);
  core::Uuid field_card_;
  // Connection drags (node_graph_canvas_wire_drag.cpp): cards react to the wire under the
  // cursor, and the view pans while the cursor is near or past its edges.
  void wireHover();
  void updateWirePan();
  void stepWirePan();
  QPointF wirePanVelocity() const;
  QTimer* wire_pan_{};
  // Z zoom (node_graph_canvas_zoom.cpp), like the canvas Zoom tool: tap for sticky Zoom,
  // or hold and drag temporarily around the pressed point.
  bool zoomKey(QKeyEvent* event);
  bool zoomPointer(QMouseEvent* event);
  void applyZoom(QPointF position);
  void cancelZoom();
  struct Zoom final {
    bool mode{}, active{}, held{}, used{};
    int key{};
    QPointF start, anchor, start_center;
    double start_scale{1.0};
  };
  Zoom zoom_;
  struct Wire { std::optional<GraphOutput> source; std::optional<GraphSocket> origin; QPointF press; };
  LatestPointerFrameCoalescer pointer_updates_;
  core::NodeGraphTag graph_;
  core::Uuid raised_card_;
  mutable std::unordered_map<std::string, NodeGraphCard> cards_;
  NodeGraphCardEditor* native_editor_{};
  std::unique_ptr<NodeGraphRowPainter> row_painter_;
  std::shared_ptr<NodeGraphCardCache> card_cache_{std::make_shared<NodeGraphCardCache>()};
  std::vector<core::PropertyGraphNode> start_nodes_, drag_nodes_;
  std::vector<core::Uuid> selected_, start_selection_;
  std::vector<core::GraphDiagnostic> diagnostics_;
  std::vector<GraphConnectionEdit> extraction_edits_;
  std::vector<QRectF> loop_zones_;
  std::vector<QString> loop_zone_labels_;
  std::optional<Wire> wire_;
  struct ListDrag { core::Uuid node, item; QPointF press, scene; };
  std::optional<ListDrag> list_drag_;
  std::optional<GraphInsertion> insertion_;
  std::optional<QPointF> marquee_;
  QPointF last_, cursor_;
  QPointF drag_press_, drag_origin_, drag_offset_;
  // The pressed node's start position; grid snapping places this node exactly.
  QPointF drag_anchor_;
  QPointF pan_start_, pan_latest_;
  QPoint pan_scroll_;
  double frame_{}, fps_{30};
  bool initialized_{}, dragging_{}, panning_{}, moved_{}, copy_drag_{}, instance_drag_{}, extract_drag_{};
  bool card_recovery_pending_{}, viewer_click_{}, pan_stylus_motion_{};
  bool loop_zones_dirty_{true};
  std::uint64_t paint_events_{}, damage_rects_{}, damage_pixels_{}, full_viewport_paints_{}, background_paints_{};
};
} // namespace vecto::ui::windows
