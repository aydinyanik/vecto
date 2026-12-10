#include "node_graph_canvas.hpp"
#include "vecto/core/fx_graph.hpp"
#include "node_graph_canvas_cards.hpp"
#include "node_graph_preferences.hpp"
#include "ui_theme.hpp"
#include "node_graph_card_accessibility.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "../system_cursor.hpp"
#include "hotkey_preferences.hpp"
#include "../tablet_input.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QMimeData>
#include <QtCore/QUrl>
#include <QtGui/QTabletEvent>
#include <QtGui/QPaintEvent>
#include <QtGui/QTextDocument>
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
namespace {
// Grid marks darken the themed background by a fixed amount in every theme.
QColor darkened(QColor color, int amount) {
  return QColor(std::max(color.red() - amount, 0), std::max(color.green() - amount, 0),
                std::max(color.blue() - amount, 0));
}

bool from_stylus(const QMouseEvent& event) {
  const auto* device = event.pointingDevice();
  return device && (device->type() == QInputDevice::DeviceType::Stylus ||
      device->type() == QInputDevice::DeviceType::Airbrush || device->type() == QInputDevice::DeviceType::Puck);
}
}  // namespace

GraphOutput::GraphOutput(core::Uuid id, std::string port)
  : node(std::move(id)), socket(std::move(port)) {}

void NodeGraphCanvas::configureNativeEditor(core::EditorServices& editor,
    std::function<NodeGraphNativeRow::Addresses(const core::Uuid&)> addresses,
    std::function<void()> changed, std::function<void(QString)> failed) {
  NodeGraphCanvasCards::configure(*this, editor, std::move(addresses), std::move(changed), std::move(failed));
}
QWidget* NodeGraphCanvas::activateNativeField(const core::Uuid& node, std::string_view property, bool focus) {
  return NodeGraphCanvasCards::activate(*this, node, property, focus);
}

NodeGraphCanvas::NodeGraphCanvas(QWidget* parent)
  : QGraphicsView(parent),
    pointer_updates_(this, [this](QPointF position) { applyPointer(position); }) {
  setObjectName("nodeGraphCanvas"); setAccessibleName("Property node graph");
  setFocusPolicy(Qt::StrongFocus); setMinimumSize(240, 140); setMouseTracking(true);
  setAcceptDrops(true);
  setFrameShape(QFrame::NoFrame); setRenderHint(QPainter::Antialiasing);
  // Node settings In Attributes or On nodes: cards relayout at once (MAT-010).
  connect(&node_graph_preferences(), &NodeGraphPreferences::changed, this, [this] {
    syncCards();
    repaintCanvas();
  });
  // Value-only edits repaint cards, not the unchanged grid and connections.
  // Integral display scales can safely reuse Qt's scrolling background cache.
  setCacheMode(QGraphicsView::CacheBackground);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setTransformationAnchor(NoAnchor); setResizeAnchor(NoAnchor);
  setScene(new QGraphicsScene(this)); scene()->setSceneRect(-100000, -100000, 200000, 200000);
  install_node_graph_card_accessibility(*this);
}

const std::vector<core::Uuid>& NodeGraphCanvas::selectedNodes() const { return selected_; }

NodeGraphNode* NodeGraphCanvas::nodeWidget(const core::Uuid& id) const {
  const auto* card = nodeCard(id); return card ? card->widget : nullptr;
}
NodeGraphCard* NodeGraphCanvas::nodeCard(const core::Uuid& id) const {
  const auto at = cards_.find(id.text()); return at == cards_.end() ? nullptr : &at->second;
}

void NodeGraphCanvas::selectNode(core::Uuid id) { selected_ = {std::move(id)}; selectionUpdated(); }

void NodeGraphCanvas::selectNodes(std::vector<core::Uuid> ids) { selected_ = std::move(ids); selectionUpdated(); }

void NodeGraphCanvas::setDiagnostics(std::vector<core::GraphDiagnostic> diagnostics) {
  if (diagnostics.empty() && diagnostics_.empty()) return;
  diagnostics_ = std::move(diagnostics); syncCards();
}

void NodeGraphCanvas::setGraph(const core::NodeGraphTag* graph, double frame, double fps) {
  // An Image Texture's file can change while the graph does not (Reload); an unchanged
  // picture returns at once.
  if (textureThumbnail)
    for (auto& [id, card] : cards_)
      if (card.widget && card.node().kind == core::PropertyGraphNodeKind::shader_image_texture)
        card.widget->setThumbnail(textureThumbnail(card.node()));
  // Unchanged input needs no card sync. Drags always sync because graph_ holds their preview.
  if (!dragging_ && frame == frame_ && fps == fps_ && (graph ? *graph == graph_ : graph_ == core::NodeGraphTag{})) return;
  frame_ = frame; fps_ = fps;
  const auto id = graph ? graph->id : core::Uuid{};
  if (id != graph_.id) { if (native_editor_) native_editor_->clear(true); cancelGesture(); selected_.clear(); raised_card_ = {}; resetView(); }
  if (!dragging_) graph_ = graph ? *graph : core::NodeGraphTag{};
  std::erase_if(selected_, [&](const auto& node) { return !core::graph_node(graph_, node); });
  syncCards();
}

void NodeGraphCanvas::frameAll(bool selected_only) {
  QRectF bounds;
  for (const auto& node : graph_.nodes) if (!selected_only || isSelected(node.id)) bounds = bounds.united(bodyRect(node));
  if (bounds.isEmpty()) return;
  const auto zoom = std::clamp(std::min((viewport()->width() - 60.) / bounds.width(), (viewport()->height() - 60.) / bounds.height()), .25, 2.);
  setTransform(QTransform::fromScale(zoom, zoom)); centerOn(bounds.center());
}

core::Point NodeGraphCanvas::insertionPosition() const {
  const auto center = mapToScene(viewport()->rect().center()); return {center.x() - 110, center.y() - 60};
}

QPointF NodeGraphCanvas::connectionPreviewEndpoint() const {
  if (wire_) {
    if (wire_->origin) if (const auto source = outputAt(cursor_, 22, wire_->origin->node))
      return outputPosition(*core::graph_node(graph_, source->node), source->socket).value_or(cursor_);
    if (wire_->source) {
      if (const auto target = inputAt(cursor_, 22, wire_->source->node, true)) return *inputPosition(*core::graph_node(graph_, target->node), target->port);
    }
  }
  return cursor_;
}

const std::optional<GraphInsertion>& NodeGraphCanvas::insertionPreview() const { return insertion_; }

void NodeGraphCanvas::scrollContentsBy(int dx, int dy) {
  // Viewport scrolling also blits integer device pixels, so at fractional DPR a pan
  // repaints the viewport. Item updates keep minimal regions: a value edit repaints
  // its card, not the whole grid and every connection.
  const auto dpr = viewport()->devicePixelRatioF();
  if (qFuzzyCompare(dpr, std::round(dpr))) { QGraphicsView::scrollContentsBy(dx, dy); return; }
  const auto mode = viewportUpdateMode(); setViewportUpdateMode(FullViewportUpdate);
  QGraphicsView::scrollContentsBy(dx, dy); setViewportUpdateMode(mode);
  NodeGraphCanvasCards::invalidatePanEdges(*this, dx, dy);
}

bool NodeGraphCanvas::viewportEvent(QEvent* event) {
  if (tabletPan(event)) return true;
  if (event->type() == QEvent::Paint) {
    // The background cache scrolls by integer device pixels; at fractional DPR it
    // would accumulate rounded pan offsets. Read the live DPR so moving between
    // differently scaled screens is safe.
    const auto dpr = viewport()->devicePixelRatioF();
    setCacheMode(qFuzzyCompare(dpr, std::round(dpr)) ? CacheBackground : CacheNone);
  }
  if (event->type() == QEvent::ToolTip && !wire_ && !dragging_ && !popupActive()) {
    auto* help = static_cast<QHelpEvent*>(event); const auto at = mapToScene(help->pos());
    QString type;
    // A card's Node and Fields tab icons (MAT-012).
    const auto* tabs = cardAt(at);
    if (tabs && tabs->painted && !tabs->painted->tabHelp(at).isEmpty()) {
      type = tabs->painted->tabHelp(at);
    } else if (const auto input = inputAt(at)) {
      if (const auto* card = nodeCard(input->node)) {
        type = card->inputSocketHelp(input->port);
        if (type.isEmpty()) type = card->inputSocketType(input->port);
      }
    } else if (const auto output = outputAt(at)) {
      if (const auto* card = nodeCard(output->node)) {
        type = card->outputSocketHelp(output->socket);
        if (type.isEmpty()) type = card->outputType(output->socket);
      }
    } else if (const auto list = listRowHelp(at); !list.isEmpty()) {
      type = list;
    } else if (const auto* card = cardAt(at); card && card->painted) {
      // A painted row's own help (the same text its live editor carries).
      if (const auto* row = card->painted->rowAt(at); row && row->visible) type = card->painted->fieldHelp(*row);
      // Rich text, so Qt wraps a long description instead of drawing one line.
      if (!type.isEmpty() && !Qt::mightBeRichText(type)) type = "<p>" + type.toHtmlEscaped() + "</p>";
    } else if (!card) if (const auto wire = wireAt(at)) {
      if (const auto* card = nodeCard(wire->source->node)) type = card->outputType(wire->source->socket);
    }
    if (!type.isEmpty()) { QToolTip::showText(help->globalPos(), type, viewport()); event->accept(); return true; }
  }
  return QGraphicsView::viewportEvent(event);
}

// Local PNG and JPEG files of a drag from the file manager.
static QStringList dropped_image_files(const QMimeData* mime) {
  QStringList result;
  if (!mime || !mime->hasUrls()) return result;
  for (const auto& url : mime->urls()) {
    if (!url.isLocalFile()) continue;
    const auto path = url.toLocalFile();
    const auto suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "png" || suffix == "jpg" || suffix == "jpeg") result.push_back(path);
  }
  return result;
}

// Objects drop as Object Properties nodes, Object Manager tags and FX rows as tag property nodes;
// image files on a Material graph as Image Texture nodes.
bool NodeGraphCanvas::acceptsDrop(const QMimeData* mime) const {
  if (canDropFiles && canDropFiles() && !dropped_image_files(mime).isEmpty()) return true;
  if (const auto tag = owner_tag_from_mime(mime)) return canDropTag && canDropTag(*tag);
  const auto id = object_reference_from_mime(mime);
  return id && canDropObject && canDropObject(*id);
}

void NodeGraphCanvas::dragEnterEvent(QDragEnterEvent* event) {
  if (acceptsDrop(event->mimeData())) { event->setDropAction(Qt::CopyAction); event->accept(); }
  else QGraphicsView::dragEnterEvent(event);
}

void NodeGraphCanvas::dragMoveEvent(QDragMoveEvent* event) {
  if (acceptsDrop(event->mimeData())) {
    event->setDropAction(Qt::CopyAction); event->accept();
    // An Object Manager Field shows the Fields tab of the card under it (MAT-012).
    const auto id = object_reference_from_mime(event->mimeData());
    const bool field = id && isFieldObject && isFieldObject(*id);
    springFieldCard(field ? fieldCardAt(mapToScene(event->position().toPoint())) : nullptr);
  } else {
    QGraphicsView::dragMoveEvent(event);
  }
}

void NodeGraphCanvas::dragLeaveEvent(QDragLeaveEvent* event) {
  springFieldCard(nullptr);
  QGraphicsView::dragLeaveEvent(event);
}

void NodeGraphCanvas::dropEvent(QDropEvent* event) {
  if (!acceptsDrop(event->mimeData())) { QGraphicsView::dropEvent(event); return; }
  const auto point = mapToScene(event->position().toPoint());
  if (const auto files = dropped_image_files(event->mimeData()); !files.isEmpty() && canDropFiles && canDropFiles()) {
    if (filesDropped) filesDropped(files, {point.x(), point.y()});
    event->setDropAction(Qt::CopyAction); event->accept(); return;
  }
  if (auto* card = field_card_.empty() ? nullptr : nodeCard(field_card_); card && card->painted && fieldObjectDropped) {
    const auto id = *object_reference_from_mime(event->mimeData());
    const auto port = fieldSocketAt(*card, point);
    card->painted->setTab(NodeGraphCardTab::fields);
    springFieldCard(nullptr);
    fieldObjectDropped(id, card->node().id, port, viewport()->mapToGlobal(event->position().toPoint()));
    event->setDropAction(Qt::CopyAction); event->accept(); return;
  }
  if (const auto tag = owner_tag_from_mime(event->mimeData())) { if (tagDropped) tagDropped(*tag, {point.x(), point.y()}); }
  else if (objectDropped) objectDropped(*object_reference_from_mime(event->mimeData()), {point.x(), point.y()},
                                       viewport()->mapToGlobal(event->position().toPoint()));
  event->setDropAction(Qt::CopyAction); event->accept();
}

void NodeGraphCanvas::paintEvent(QPaintEvent* event) {
  if (MotionPathUiEventTrace::active) {
    ++paint_events_; damage_rects_ += event->region().rectCount();
    for (const auto& rect : event->region()) damage_pixels_ += std::uint64_t(rect.width()) * rect.height();
    full_viewport_paints_ += QRegion(viewport()->rect()).subtracted(event->region()).isEmpty();
  }
  QGraphicsView::paintEvent(event);
}

void NodeGraphCanvas::drawBackground(QPainter* p, const QRectF& exposed) {
  MotionPathUiStageScope stage("node_cards.background_wires");
  if (MotionPathUiEventTrace::active) ++background_paints_;
  const QColor background = neutral_theme_color(QColor("#191C1E"));
  p->fillRect(exposed, background);
  // Dot grid: 2 screen-pixel dots every grid cell over 1-pixel lines.
  // Unantialiased rects and cosmetic lines take the raster fast paths, and the
  // background cache keeps them out of card-only repaints.
  const double dot = 2 / transform().m11();
  const bool antialiased = p->testRenderHint(QPainter::Antialiasing);
  p->setRenderHint(QPainter::Antialiasing, false);
  const double first_x = std::floor((exposed.left() - dot) / gridSpacing) * gridSpacing;
  const double first_y = std::floor((exposed.top() - dot) / gridSpacing) * gridSpacing;
  // Grid lines sit under the dots at 60% of the dots' contrast.
  // Light themes need 50% more darkening for the same visual weight.
  const bool light = is_light_theme(ui_theme());
  QPen line_pen(darkened(background, light ? 15 : 10), 1);
  line_pen.setCosmetic(true);
  p->setPen(line_pen);
  std::vector<QLineF> lines;
  for (double x = first_x; x < exposed.right() + dot; x += gridSpacing)
    lines.emplace_back(x, exposed.top(), x, exposed.bottom());
  for (double y = first_y; y < exposed.bottom() + dot; y += gridSpacing)
    lines.emplace_back(exposed.left(), y, exposed.right(), y);
  p->drawLines(lines.data(), int(lines.size()));
  p->setPen(Qt::NoPen);
  p->setBrush(darkened(background, light ? 24 : 16));
  std::array<QRectF, 256> dots;
  int count = 0;
  for (double x = first_x; x < exposed.right() + dot; x += gridSpacing)
    for (double y = first_y; y < exposed.bottom() + dot; y += gridSpacing) {
      dots[std::size_t(count++)] = QRectF(x - dot / 2, y - dot / 2, dot, dot);
      if (count == int(dots.size())) {
        p->drawRects(dots.data(), count);
        count = 0;
      }
    }
  if (count != 0) p->drawRects(dots.data(), count);
  p->setRenderHint(QPainter::Antialiasing, antialiased);
  if (loop_zones_dirty_) {
    // Loop membership and card bounds are scene-space state, unchanged by panning.
    loop_zones_.clear();
    loop_zone_labels_.clear();
    for (const auto& begin : graph_.nodes) if (begin.kind == core::PropertyGraphNodeKind::loop_begin) {
      QRectF zone = bodyRect(begin);
      if (const auto* end = core::graph_node(graph_, begin.loop_partner)) zone = zone.united(bodyRect(*end));
      for (const auto& node : graph_.nodes) {
        std::string error; const auto scope = core::graph_loop_scope(graph_, node.id, error);
        if (std::ranges::find(scope, begin.id) != scope.end()) zone = zone.united(bodyRect(node));
      }
      loop_zones_.push_back(zone.adjusted(-22, -42, 22, 22));
      loop_zone_labels_.push_back(QStringLiteral("LOOP · Begin → Body → End"));
    }
    // FX Graph Repeat zones (docs/features/fx-graph.md, section 17).
    for (const auto& begin : graph_.nodes) if (begin.kind == core::PropertyGraphNodeKind::fx_repeat_begin) {
      QRectF zone = bodyRect(begin);
      if (const auto* end = core::fx_graph_repeat_partner(graph_, begin)) zone = zone.united(bodyRect(*end));
      for (const auto& id : core::fx_graph_zone_nodes(graph_, begin))
        if (const auto* node = core::graph_node(graph_, id)) zone = zone.united(bodyRect(*node));
      loop_zones_.push_back(zone.adjusted(-22, -42, 22, 22));
      loop_zone_labels_.push_back(QStringLiteral("REPEAT · Begin → Passes → End"));
    }
    loop_zones_dirty_ = false;
  }
  for (std::size_t i = 0; i < loop_zones_.size(); ++i) {
    const auto& zone = loop_zones_[i];
    p->setBrush(theme_color(QColor(125, 102, 180, 25)));
    p->setPen(QPen(theme_color(QColor(149, 126, 197, 140)), 1 / transform().m11()));
    p->drawRoundedRect(zone, ui_corner_radius(14, this), ui_corner_radius(14, this));
    p->setPen(theme_color(QColor("#C3B0E5")));
    p->drawText(zone.adjusted(14, 5, -14, 0), Qt::AlignTop | Qt::AlignLeft, loop_zone_labels_[i]);
  }
  for (const auto& node : graph_.nodes) for (std::size_t port = 0; port < core::graph_input_count(node); ++port)
    if (core::graph_input(node, port) && (!wire_ || wire_->origin != GraphSocket{node.id, port}))
      if (const auto* source = core::graph_node(graph_, *core::graph_input(node, port)))
        if (const auto at = nodeCard(node.id) ? nodeCard(node.id)->wirePosition(port) : inputPosition(node, port)) {
          const bool replacing = insertion_ && insertion_->target == GraphSocket{node.id, port};
          if (const auto from = outputPosition(*source, core::graph_input_output(node, port)))
            drawWire(*p, *from, *at, QColor(replacing ? "#E9A76A" : "#A0ADAD"), replacing);
        }
  if (insertion_) {
    const auto* source = core::graph_node(graph_, insertion_->source.node);
    const auto* node = core::graph_node(graph_, insertion_->input.node);
    const auto* target = core::graph_node(graph_, insertion_->target.node);
    if (source && node && target) {
      if (const auto at = inputPosition(*node, insertion_->input.port)) if (const auto from = outputPosition(*source, insertion_->source.socket)) drawWire(*p, *from, *at, QColor("#E9A76A"));
      if (const auto at = inputPosition(*target, insertion_->target.port)) if (const auto from = outputPosition(*node)) drawWire(*p, *from, *at, QColor("#E9A76A"));
    }
  }
  if (wire_) {
    if (wire_->source && !(wire_->origin && outputAt(cursor_, 22, wire_->origin->node))) {
      if (const auto* source = core::graph_node(graph_, wire_->source->node)) if (const auto from = outputPosition(*source, wire_->source->socket)) drawWire(*p, *from, connectionPreviewEndpoint(), QColor("#E9A76A"));
    } else if (wire_->origin) if (const auto* target = core::graph_node(graph_, wire_->origin->node))
      if (const auto at = inputPosition(*target, wire_->origin->port)) drawWire(*p, connectionPreviewEndpoint(), *at, QColor("#E9A76A"));
  }
}

void NodeGraphCanvas::drawForeground(QPainter* p, const QRectF&) {
  if (const auto* card = interfaceDropTarget()) {
    p->setBrush(Qt::NoBrush); p->setPen(QPen(QColor("#E9A76A"), 2 / transform().m11()));
    const qreal radius = ui_corner_radius(5, this);
    p->drawRoundedRect(card->sceneBodyRect().adjusted(-2, -2, 2, 2), radius, radius);
  }
  if (wire_ && connectionPreviewEndpoint() != cursor_) {
    p->setBrush(Qt::NoBrush); p->setPen(QPen(QColor("#E9A76A"), 2 / transform().m11()));
    p->drawEllipse(connectionPreviewEndpoint(), 8 / transform().m11(), 8 / transform().m11());
  }
  if (marquee_) { p->setPen(QPen(QColor("#E9A76A"), 1 / transform().m11(), Qt::DashLine)); p->setBrush(QColor(233, 167, 106, 25)); p->drawRect(QRectF(*marquee_, cursor_).normalized()); }
  if (graph_.id.empty()) {
    const auto r = mapToScene(viewport()->rect()).boundingRect(); p->setPen(QColor("#929292"));
    p->drawText(r, Qt::AlignCenter, "Select an object and add a Node Graph");
  }
}

void NodeGraphCanvas::mousePressEvent(QMouseEvent* event) {
  // Embedded combo popups grab the scene mouse. Their rows can cover node
  // bodies or sockets; let Qt finish that interaction before canvas hit tests.
  if (popupActive()) { QGraphicsView::mousePressEvent(event); return; }
  if (zoomPointer(event)) return;
  viewer_click_ = false;
  last_ = event->position(); cursor_ = mapToScene(last_.toPoint());
  if (event->button() == Qt::RightButton && event->modifiers().testFlag(Qt::ShiftModifier)) {
    const auto output = outputAt(cursor_);
    const auto* card = cardAt(cursor_);
    if (output || (card && core::graph_node_type(card->node().kind)->has_output)) {
      const auto source = output.value_or(GraphOutput{card ? card->node().id : core::Uuid{}});
      cancelGesture(); setFocus(); scene()->setFocusItem(nullptr); viewer_click_ = true;
      if (viewerRequested) viewerRequested(source);
      event->accept(); return;
    }
  }
  if (event->button() == Qt::MiddleButton) {
    // A pen side button already began the pan as a tablet event.
    if (!panning_) {
      // A Wayland pen side button presses at the parked mouse pointer; use the pen's position.
      beginPan(vecto::ui::TabletInput::parked_pointer(*event)
          ? viewport()->mapFromGlobal(QPointF(vecto::ui::TabletInput::cursor_position())) : event->position());
    }
    event->accept(); return;
  }
  if (event->button() != Qt::LeftButton && event->button() != Qt::RightButton) { QGraphicsView::mousePressEvent(event); return; }
  if (auto* card = cardAt(cursor_); event->button() == Qt::LeftButton && card && card->painted)
    if (const auto tab = card->painted->tabAt(cursor_)) {
      setFocus(); scene()->setFocusItem(nullptr);
      card->painted->setTab(*tab); repaintCanvas(); event->accept(); return;
    }
  if (const auto port = inputAt(cursor_)) {
    setFocus(); scene()->setFocusItem(nullptr);
    if (event->button() == Qt::RightButton) { event->accept(); return; }
    const auto* node = core::graph_node(graph_, port->node);
    wire_ = Wire{sourceOf(*node, port->port), port, event->position()}; repaintCanvas(); return;
  }
  if (const auto source = outputAt(cursor_)) {
    setFocus(); scene()->setFocusItem(nullptr);
    if (event->button() == Qt::LeftButton) { wire_ = Wire{source, {}, event->position()}; repaintCanvas(); }
    event->accept(); return;
  }
  if (event->button() == Qt::RightButton) { raiseCard(cardAt(cursor_)); QGraphicsView::mousePressEvent(event); return; }
  if (auto* card = cardAt(cursor_)) {
    raiseCard(card);
    const auto id = card->node().id;
    const auto position = card->node().position;
    const bool on_field = card->fieldAt(cursor_ - QPointF(position.x - NodeGraphNode::margin, position.y - NodeGraphNode::margin));
    const auto selected = std::ranges::find(selected_, id);
    // A section header folds before the card is selected: selecting refreshes the panel, which
    // could rebuild the card under this press, so a first click on an unselected card's header
    // did not fold it.
    // A fold moves the rows below it: the live editor follows its row, and closes when the
    // fold hides that row, so no hidden control keeps keyboard focus.
    if (on_field && card->painted && card->painted->toggleGroup(cursor_)) {
      if (native_editor_ && native_editor_->control() && !NodeGraphCanvasCards::placeEditor(*this) &&
          native_editor_->node() == id)
        native_editor_->clear();
      if (selected == selected_.end()) {
        selected_ = {id};
        selectionUpdated();
      }
      return;
    }
    if (!on_field && event->modifiers().testFlag(Qt::ControlModifier) && !event->modifiers().testFlag(Qt::AltModifier)) {
      if (selected == selected_.end()) selected_.push_back(id); else selected_.erase(selected);
      selectionUpdated();
    } else if (selected == selected_.end()) { selected_ = {id}; selectionUpdated(); }
    if (on_field && card->painted && listPress(*card, *event)) return;
    if (on_field) { QGraphicsView::mousePressEvent(event); return; }
    setFocus(); scene()->setFocusItem(nullptr); start_nodes_ = graph_.nodes; start_selection_ = selected_;
    drag_press_ = event->position(); drag_origin_ = cursor_; drag_offset_ = {};
    drag_anchor_ = QPointF(position.x, position.y);
    copy_drag_ = event->modifiers().testFlag(Qt::AltModifier);
    instance_drag_ = copy_drag_ && event->modifiers().testFlag(Qt::ControlModifier);
    extract_drag_ = !copy_drag_ && event->modifiers().testFlag(Qt::ShiftModifier); extraction_edits_.clear();
    dragging_ = !selected_.empty(); moved_ = false; pointer_updates_.begin_gesture(); return;
  }
  setFocus(); scene()->setFocusItem(nullptr);
  if (!event->modifiers().testFlag(Qt::ControlModifier)) selected_.clear();
  marquee_ = cursor_; selectionUpdated();
}

void NodeGraphCanvas::mouseMoveEvent(QMouseEvent* event) {
  if (zoomPointer(event)) return;
  last_ = event->position(); cursor_ = mapToScene(last_.toPoint());
  if (panning_) {
    if (notePanMotion(*event)) pointer_updates_.offer(event->position());
    event->accept(); return;
  }
  if (dragging_) {
    pointer_updates_.offer(event->position()); event->accept(); return;
  }
  if (list_drag_) { event->accept(); return; }
  if (wire_) {
    wireHover();
    updateWirePan();
  } else if (!marquee_) QGraphicsView::mouseMoveEvent(event);
  if (wire_ || marquee_) repaintCanvas();
}

void NodeGraphCanvas::mouseReleaseEvent(QMouseEvent* event) {
  if (zoomPointer(event)) return;
  if (panning_ && event->button() == Qt::MiddleButton) {
    endPan(pan_stylus_motion_ && !from_stylus(*event) ? pan_latest_ : event->position()); event->accept(); return;
  }
  if (event->button() != Qt::LeftButton) { QGraphicsView::mouseReleaseEvent(event); return; }
  cursor_ = mapToScene(event->position().toPoint());
  if (listRelease(*event)) return;
  if (wire_) {
    const bool expose = interfaceDropTarget() != nullptr;
    const auto wire = *wire_; wire_.reset();
    if (expose) {
      restoreGroups(); interfaceSocketRequested(wire.origin, wire.origin ? std::nullopt : wire.source);
      repaintCanvas(); return;
    }
    std::vector<GraphConnectionEdit> edits;
    if (const auto output = outputAt(cursor_, 22, wire.origin ? std::optional{wire.origin->node} : std::nullopt); output && wire.origin) edits.push_back({*wire.origin, output});
    else if (wire.source) {
      const auto target = inputAt(cursor_, 22, wire.source->node, true);
      // A Field wire over a card's Fields tab (MAT-012): wired there, or pick a Field socket.
      if (!wire.origin && !field_card_.empty()) {
        if (!target || target->node != field_card_) {
          const bool handled = dropDraggedField(*wire.source, false, event->globalPosition().toPoint());
          restoreGroups();
          if (handled) return;
        } else if (auto* card = nodeCard(field_card_); card && card->painted) {
          card->painted->setTab(NodeGraphCardTab::fields);
        }
      }
      // Dropped on an FX node's body, or a compact card's (node settings In Attributes):
      // pick the parameter to drive.
      if (!target && !wire.origin && parameterDropRequested)
        if (const auto* card = cardAt(cursor_);
            card && (core::fx_graph_member_node(card->node().kind) ||
                     (card->painted && card->painted->compact() &&
                      (core::graph_is_native(card->node().kind) || !card->painted->drivableSettings().empty()))) &&
            card->node().id != wire.source->node) {
          restoreGroups();
          parameterDropRequested(*wire.source, card->node().id, event->globalPosition().toPoint());
          repaintCanvas();
          return;
        }
      if (wire.origin && wire.origin != target) edits.push_back({*wire.origin, {}});
      if (target) edits.push_back({*target, wire.source});
    }
    restoreGroups();
    if (!edits.empty() && connectionsChanged) connectionsChanged(edits);
    else if (!(wire.origin && wire.source) && (event->position() - wire.press).manhattanLength() >= QApplication::startDragDistance() &&
        !cardAt(cursor_) && !inputAt(cursor_, 22) && !outputAt(cursor_, 22) && !wireAt(cursor_) && connectionNodeRequested)
      connectionNodeRequested(wire.origin, wire.source, event->globalPosition().toPoint(), {cursor_.x(), cursor_.y()});
    repaintCanvas(); return;
  }
  if (dragging_) {
    pointer_updates_.flush(event->position());
    dragging_ = false;
    if (copy_drag_) {
      const auto ids = start_selection_; const auto offset = drag_offset_;
      const bool commit = moved_, instance = instance_drag_;
      graph_.nodes = start_nodes_; selected_ = start_selection_;
      copy_drag_ = instance_drag_ = moved_ = false; syncCards();
      if (commit && nodesDuplicated) nodesDuplicated(ids, {offset.x(), offset.y()}, instance);
      repaintCanvas(); return;
    }
    // A Field node dropped on a card's Fields tab (MAT-012).
    if (const auto field = draggedField(); field && !field_card_.empty()) {
      setInsertion({});
      if (dropDraggedField(*field, true, event->globalPosition().toPoint())) { moved_ = false; return; }
    }
    auto edits = extraction_edits_; extraction_edits_.clear(); extract_drag_ = false;
    if (insertion_) {
      edits = {{insertion_->input, insertion_->source}, {insertion_->target, insertion_->input.node}};
      makeRoomForInsertion(*insertion_);
    }
    setInsertion({});
    if (moved_ && nodesDropped) { const auto nodes = graph_.nodes; nodesDropped(nodes, edits); }
    repaintCanvas(); return;
  }
  if (marquee_) {
    const auto bounds = QRectF(*marquee_, cursor_).normalized(); marquee_.reset();
    for (const auto& node : graph_.nodes) if (bounds.intersects(bodyRect(node)) && !isSelected(node.id)) selected_.push_back(node.id);
    selectionUpdated(); return;
  }
  QGraphicsView::mouseReleaseEvent(event);
}

void NodeGraphCanvas::wheelEvent(QWheelEvent* event) {
  if (popupActive()) { QGraphicsView::wheelEvent(event); return; }
  const auto before = mapToScene(event->position().toPoint());
  const auto zoom = std::clamp(transform().m11() * std::pow(1.0015, event->angleDelta().y()), .25, 2.5);
  setTransform(QTransform::fromScale(zoom, zoom));
  centerOn(mapToScene(viewport()->rect().center()) + before - mapToScene(event->position().toPoint())); event->accept();
}

void NodeGraphCanvas::contextMenuEvent(QContextMenuEvent* event) {
  if (viewer_click_ && event->reason() == QContextMenuEvent::Mouse) { viewer_click_ = false; event->accept(); return; }
  const bool keyboard = event->reason() == QContextMenuEvent::Keyboard;
  const auto at = mapToScene(event->pos());
  if (!keyboard && !popupActive()) {
    const auto input = inputAt(at); const auto output = outputAt(at);
    if (input || output) {
      cancelGesture(); setFocus(); scene()->setFocusItem(nullptr);
      if (socketContextMenuRequested) socketContextMenuRequested(input, input ? std::nullopt : output, event->globalPos());
      event->accept(); return;
    }
  }
  auto* card = keyboard && !selected_.empty() ? nodeCard(selected_.front()) : cardAt(at);
  const bool field = card && card->fieldAt(card->item()->mapFromScene(at));
  if (!keyboard && field && !popupActive() && listItemMenu(*card, at, event->globalPos())) { event->accept(); return; }
  // Embedded fields retain their own Reset/Animation/text menus.
  if (popupActive() || (keyboard ? scene()->focusItem() != nullptr : field)) {
    if (keyboard) {
      if (auto* focus = scene()->focusItem())
        if (auto* proxy = dynamic_cast<QGraphicsProxyWidget*>(focus->topLevelItem()))
          if (auto* widget = dynamic_cast<NodeGraphNode*>(proxy->widget())) raiseCard(nodeCard(widget->node().id));
    } else raiseCard(card);
    QGraphicsView::contextMenuEvent(event); return;
  }
  const auto id = card ? card->node().id : core::Uuid{};
  cancelGesture(); setFocus(); scene()->setFocusItem(nullptr);
  if (!id.empty() && !isSelected(id)) { selected_ = {id}; selectionUpdated(); }
  if (contextMenuRequested) contextMenuRequested(id, event->globalPos(), {at.x(), at.y()});
  event->accept();
}

bool NodeGraphCanvas::event(QEvent* event) {
  if (event->type() == QEvent::KeyPress && scene() && !scene()->focusItem()) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) { keyPressEvent(key); return true; }
  }
  // The Zoom key (Z) zooms this graph while it has focus, not the canvas.
  if (event->type() == QEvent::ShortcutOverride && scene() && !scene()->focusItem()) {
    const auto* key = static_cast<QKeyEvent*>(event);
    const bool engaged = zoom_.mode || zoom_.active;
    if (hotkeys().matches(QStringLiteral("ZoomTool"), *key) || (engaged && key->key() == Qt::Key_Escape)) {
      event->accept();
      return true;
    }
  }
  if (event->type() == QEvent::FocusOut || event->type() == QEvent::WindowDeactivate) cancelZoom();
  return QGraphicsView::event(event);
}

void NodeGraphCanvas::keyPressEvent(QKeyEvent* event) {
  if (const auto* focus = scene()->focusItem(); focus && focus->hasFocus() && !wire_ && !dragging_) { QGraphicsView::keyPressEvent(event); return; }
  if (zoomKey(event)) return;
  if (event->key() == Qt::Key_Escape) { cancelGesture(); return; }
  if (event->key() == Qt::Key_G && event->modifiers().testFlag(Qt::ControlModifier)) {
    const auto action = event->modifiers().testFlag(Qt::AltModifier) ? ungroupRequested : groupRequested;
    if (action) action(); return;
  }
  if (event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab) {
    if (event->key() == Qt::Key_Backtab || event->modifiers().testFlag(Qt::ShiftModifier)) { if (parentGroupRequested) parentGroupRequested(); }
    else if (selected_.size() == 1 && enterGroupRequested) enterGroupRequested(selected_.front());
    return;
  }
  // Frame Selected follows the application hotkey (F by default); Home frames everything.
  const bool frame_selected = hotkeys().matches(QStringLiteral("FrameSelected"), *event);
  if (frame_selected || event->key() == Qt::Key_Home) { frameAll(frame_selected && !selected_.empty()); return; }
  if (hotkeys().matches(QStringLiteral("NodeGraphArrange"), *event)) { arrangeNodes(); return; }
  if (event->matches(QKeySequence::Copy)) { if (copyRequested) copyRequested(); return; }
  if (event->matches(QKeySequence::Cut)) { if (cutRequested) cutRequested(); return; }
  if (event->matches(QKeySequence::Paste)) { if (pasteRequested) pasteRequested(); return; }
  if (event->key() == Qt::Key_D && event->modifiers().testFlag(Qt::ControlModifier)) { if (duplicateRequested) duplicateRequested(); return; }
  if (event->key() == Qt::Key_F2) { if (renameRequested) renameRequested(); return; }
  if (event->matches(QKeySequence::SelectAll)) { selected_.clear(); for (const auto& node : graph_.nodes) selected_.push_back(node.id); selectionUpdated(); return; }
  if (event->key() == Qt::Key_A && event->modifiers().testFlag(Qt::ShiftModifier)) { if (addNodeRequested) addNodeRequested(); return; }
  if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) { if (deleteSelection) deleteSelection(); return; }
  QGraphicsView::keyPressEvent(event);
}

void NodeGraphCanvas::resizeEvent(QResizeEvent* event) {
  const auto top_left = initialized_ ? mapToScene(QPoint{}) : QPointF(-20, -20);
  QGraphicsView::resizeEvent(event); initialized_ = true;
  centerOn(top_left + QPointF(viewport()->width(), viewport()->height()) / (2 * transform().m11()));
}

void NodeGraphCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) { QGraphicsView::mouseDoubleClickEvent(event); return; }
  const auto at = mapToScene(event->position().toPoint());
  const auto* card = cardAt(at);
  // Fields and sockets keep their own double-click behavior.
  if ((card && card->fieldAt(card->item()->mapFromScene(at))) || inputAt(at) || outputAt(at)) {
    QGraphicsView::mouseDoubleClickEvent(event);
    return;
  }
  cancelGesture();
  event->accept();
  // Empty space: the panel goes up one group level, or frames everything at the top level.
  if (!card) {
    if (emptyDoubleClicked) emptyDoubleClicked();
    else frameAll();
    return;
  }
  // A group card opens the group; any other card frames the selection.
  if (card->node().kind == core::PropertyGraphNodeKind::group) {
    if (enterGroupRequested) enterGroupRequested(card->node().id);
    return;
  }
  frameAll(!selected_.empty());
}

void NodeGraphCanvas::leaveEvent(QEvent* event) {
  if (wire_) restoreGroups();
  QGraphicsView::leaveEvent(event);
}

void NodeGraphCanvas::hideEvent(QHideEvent* event) { cancelZoom(); cancelGesture(); QGraphicsView::hideEvent(event); }

void NodeGraphCanvas::showEvent(QShowEvent* event) { QGraphicsView::showEvent(event); syncCards(); }

bool NodeGraphCanvas::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::UpdateRequest)
    if (auto* card = dynamic_cast<NodeGraphNode*>(watched); card && card->graphicsProxyWidget())
      // Qt paints a partial item-cache update into a sub-pixmap at a logical origin that is
      // fractional in device pixels at zoom/fractional scale, so its pixels drift from a
      // fresh repaint. Invalidate the whole card cache; panning still reuses it.
      card->graphicsProxyWidget()->update();
  if (event->type() == QEvent::Hide && dynamic_cast<NodeGraphNode*>(watched)) recoverCardVisibility();
  return QGraphicsView::eventFilter(watched, event);
}

void NodeGraphCanvas::beginPan(QPointF position) {
  // Capture so the release reaches the canvas even when Wayland reports a pen
  // side button at a parked pointer over another widget.
  if (QWidget::mouseGrabber() != viewport()) viewport()->grabMouse();
  pointer_updates_.begin_gesture();
  panning_ = true; pan_start_ = pan_latest_ = position; pan_stylus_motion_ = false;
  pan_scroll_ = {horizontalScrollBar()->value(), verticalScrollBar()->value()};
  setCursor(system_cursor(Qt::ClosedHandCursor));
}

void NodeGraphCanvas::endPan(QPointF position) {
  pointer_updates_.flush(position); panning_ = false; unsetCursor();
  if (QWidget::mouseGrabber() == viewport()) viewport()->releaseMouse();
}

// A stylus side button is a tablet event, not necessarily a synthesized mouse event.
bool NodeGraphCanvas::tabletPan(QEvent* event) {
  const auto type = event->type();
  if (type != QEvent::TabletPress && type != QEvent::TabletMove && type != QEvent::TabletRelease) return false;
  auto* tablet = static_cast<QTabletEvent*>(event);
  // viewportEvent sees pen hover that QWidget::event drops without tablet tracking.
  // Leave it to Qt's synthesized stylus mouse moves, like the canvas: when Wayland
  // reports the side button as a pointer button, the pen hovers with no buttons.
  if (tablet->buttons() == Qt::NoButton && type == QEvent::TabletMove) return false;
  if (type == QEvent::TabletPress && tablet->button() == Qt::MiddleButton && !popupActive()) {
    if (!panning_) beginPan(tablet->position());
  } else if (!panning_) {
    return false;
  } else if (type == QEvent::TabletMove) {
    if (tablet->buttons().testFlag(Qt::MiddleButton)) {
      pan_latest_ = tablet->position(); pan_stylus_motion_ = true;
      pointer_updates_.offer(tablet->position());
    } else endPan(tablet->position());
  } else if (type == QEvent::TabletRelease && tablet->button() == Qt::MiddleButton) {
    endPan(tablet->position());
  }
  tablet->accept(); return true;
}

// Wayland can report a stylus side button as a pointer button while the pen
// moves as a tablet: the parked pointer then sends one move back to the press
// point and releases there. Once the pen drives the pan, follow only the pen.
bool NodeGraphCanvas::notePanMotion(const QMouseEvent& event) {
  const bool stylus = from_stylus(event);
  if (pan_stylus_motion_ && !stylus) return false;
  pan_latest_ = event.position(); pan_stylus_motion_ = stylus;
  return true;
}

void NodeGraphCanvas::applyPointer(QPointF position) {
  if (zoom_.active) { applyZoom(position); return; }
  last_ = position;
  if (panning_) {
    const auto travel = position - pan_start_;
    // Scrollbars schedule the repaint using the current display's update policy.
    horizontalScrollBar()->setValue(pan_scroll_.x() - qRound(travel.x()));
    verticalScrollBar()->setValue(pan_scroll_.y() - qRound(travel.y()));
  } else if (dragging_) {
    if (updateDrag(position)) repaintCanvas();
  }
  cursor_ = mapToScene(position.toPoint());
}

bool NodeGraphCanvas::updateDrag(QPointF position) {
  if (!moved_ && (position - drag_press_).manhattanLength() < QApplication::startDragDistance()) return false;
  const bool started = !moved_;
  if (!moved_) {
    moved_ = true;
    if (copy_drag_) {
      std::unordered_map<std::string, core::Uuid> ids;
      for (const auto& id : start_selection_) ids.emplace(id.text(), core::make_uuid_v7());
      std::vector<core::PropertyGraphNode> copies;
      for (const auto& node : start_nodes_) if (isSelected(node.id)) {
        auto copy = node; copy.id = ids.at(node.id.text());
        const auto* settings = core::graph_node_settings(graph_, node.id);
        copy.settings_source = instance_drag_ && settings ? settings->id : core::Uuid{};
        for (auto& input : copy.inputs) if (input) if (const auto at = ids.find(input->text()); at != ids.end()) input = at->second;
        copies.push_back(std::move(copy));
      }
      graph_.nodes.insert(graph_.nodes.end(), copies.begin(), copies.end());
      selected_.clear(); for (const auto& node : copies) selected_.push_back(node.id);
    }
    if (extract_drag_) extractSelection();
    drag_nodes_ = graph_.nodes;
  }
  auto offset = mapToScene(position.toPoint()) - drag_origin_;
  if (node_graph_preferences().snap_to_grid()) {
    // The pressed node's top-left corner lands on a grid point; the rest of the
    // selection keeps its offsets from it.
    const QPointF target = drag_anchor_ + offset;
    const QPointF snapped(std::round(target.x() / gridSpacing) * gridSpacing,
                          std::round(target.y() / gridSpacing) * gridSpacing);
    offset = snapped - drag_anchor_;
  }
  const bool shifted = started || offset != drag_offset_;
  drag_offset_ = offset;
  if (shifted) {
    for (std::size_t i = 0; i < graph_.nodes.size(); ++i) if (isSelected(graph_.nodes[i].id))
      graph_.nodes[i].position = {drag_nodes_[i].position.x + drag_offset_.x(), drag_nodes_[i].position.y + drag_offset_.y()};
    syncCards();
    if (!copy_drag_ && !extract_drag_) updateInsertion();
  }
  // A dragged Field node shows the Fields tab of the card under the pointer (MAT-012).
  springFieldCard(draggedField() ? fieldCardAt(mapToScene(position.toPoint()), selected_.front()) : nullptr);
  return shifted;
}

void NodeGraphCanvas::extractSelection() {
  // Trace through the original main-input chain before clearing boundary wires.
  // Internal wires stay attached, so a selected chain moves as one unit.
  for (auto& node : graph_.nodes) for (std::size_t port = 0; port < node.inputs.size(); ++port) {
    const auto input = sourceOf(node, port); if (!input) continue;
    auto replacement = input;
    if (isSelected(node.id)) {
      if (!isSelected(input->node)) replacement.reset();
    } else if (isSelected(input->node)) {
      for (std::size_t depth = 0; replacement && isSelected(replacement->node) && depth < start_nodes_.size(); ++depth) {
        const auto source = std::ranges::find(start_nodes_, replacement->node, &core::PropertyGraphNode::id);
        replacement = source != start_nodes_.end() && core::graph_input_count(*source) ? sourceOf(*source, 0) : std::nullopt;
      }
      const auto* source = replacement ? nodeCard(replacement->node) : nullptr;
      const auto* target = nodeCard(node.id);
      if (!source || !target || isSelected(source->node().id) || !target->acceptsConnection(port, *source, replacement->socket)) replacement.reset();
    }
    if (replacement != input) {
      node.inputs[port] = replacement ? std::optional{replacement->node} : std::nullopt;
      node.input_outputs.resize(node.inputs.size()); node.input_outputs[port] = replacement ? replacement->socket : "";
      extraction_edits_.push_back({{node.id, port}, replacement});
    }
  }
}

void NodeGraphCanvas::restoreGroups() {
  for (auto& [id, card] : cards_) card.hoverConnection({});
  springFieldCard(nullptr);
}

void NodeGraphCanvas::setInsertion(std::optional<GraphInsertion> insertion) {
  if (insertion_ == insertion) return;
  if (insertion_) if (auto* card = nodeCard(insertion_->input.node)) card->previewInput({});
  insertion_ = std::move(insertion);
  if (insertion_) if (auto* card = nodeCard(insertion_->input.node)) card->previewInput(insertion_->input.port);
}

void NodeGraphCanvas::updateInsertion() {
  std::optional<GraphInsertion> closest;
  if (selected_.size() != 1 || !moved_) { setInsertion({}); return; }
  auto* card = nodeCard(selected_.front());
  if (!card || !core::graph_node_type(card->node().kind)->has_output ||
      std::ranges::any_of(card->node().inputs, [](const auto& input) { return input.has_value(); })) { setInsertion({}); return; }
  for (const auto& node : graph_.nodes) for (const auto& input : node.inputs)
    if (input == card->node().id) { setInsertion({}); return; }
  const auto bounds = card->sceneBodyRect();
  double nearest = std::numeric_limits<double>::max();
  QPainterPathStroker hit; hit.setWidth(12 / transform().m11());
  for (const auto& target : graph_.nodes) for (std::size_t port = 0; port < core::graph_input_count(target); ++port) {
    const auto& source_id = core::graph_input(target, port);
    const auto* source = source_id ? nodeCard(*source_id) : nullptr;
    const auto* receiver = nodeCard(target.id);
    const auto end = inputPosition(target, port);
    if (!source || !receiver || !end || !receiver->acceptsConnection(port, *card)) continue;
    const auto start = source->outputPosition(core::graph_input_output(target, port)); if (!start) continue;
    const auto path = wirePath(*start, *end);
    if (!path.boundingRect().adjusted(-12, -12, 12, 12).intersects(bounds) || !hit.createStroke(path).intersects(bounds)) continue;
    for (std::size_t input = 0; input < core::graph_input_count(card->node()); ++input) {
      if (!card->acceptsConnection(input, *source, core::graph_input_output(target, port))) continue;
      double distance = std::numeric_limits<double>::max();
      for (int step = 0; step <= 24; ++step) distance = std::min(distance, QLineF(bounds.center(), path.pointAtPercent(step / 24.)).length());
      if (distance < nearest) { nearest = distance; closest = GraphInsertion{{card->node().id, input}, {target.id, port}, {*source_id, std::string(core::graph_input_output(target, port))}}; }
      break;
    }
  }
  setInsertion(std::move(closest));
}

void NodeGraphCanvas::makeRoomForInsertion(const GraphInsertion& insertion) {
  const auto at = [this](const core::Uuid& id) {
    return std::ranges::find(graph_.nodes, id, &core::PropertyGraphNode::id);
  };
  const auto inserted = at(insertion.input.node);
  const auto source = at(insertion.source.node);
  const auto receiver = at(insertion.target.node);
  if (inserted == graph_.nodes.end() || source == graph_.nodes.end() || receiver == graph_.nodes.end()) return;
  // A wire running backwards (receiver left of its source) keeps its layout.
  const auto source_body = bodyRect(*source);
  if (receiver->position.x < source_body.left()) return;
  // At least one grid cell between the source and the inserted node; with
  // snapping on, the inserted node stays on a grid line.
  const double clear_of_source = source_body.right() + gridSpacing;
  if (inserted->position.x < clear_of_source) {
    inserted->position.x = node_graph_preferences().snap_to_grid()
        ? std::ceil(clear_of_source / gridSpacing) * gridSpacing : clear_of_source;
  }
  // Exactly one grid cell between the inserted node and the receiver: the
  // receiver and every node it feeds, directly or through other nodes, move
  // right together.
  std::unordered_set<std::string> moved{inserted->id.text()};
  const auto inserted_width = bodyRect(*inserted).width();
  const double shift = inserted->position.x + inserted_width + gridSpacing - receiver->position.x;
  if (shift > 0) {
    std::unordered_set<std::string> downstream{receiver->id.text()};
    for (bool grew = true; grew;) {
      grew = false;
      for (const auto& node : graph_.nodes) {
        if (node.id == inserted->id || downstream.contains(node.id.text())) continue;
        for (std::size_t port = 0; port < core::graph_input_count(node); ++port) {
          const auto& input = core::graph_input(node, port);
          if (input && downstream.contains(input->text())) {
            downstream.insert(node.id.text());
            grew = true;
            break;
          }
        }
      }
    }
    for (auto& node : graph_.nodes)
      if (downstream.contains(node.id.text())) node.position.x += shift;
    moved.insert(downstream.begin(), downstream.end());
  }
  // No moved node may overlap any other node, chained or not: the node further
  // right is pushed one grid cell clear, and pushed nodes push in turn. Moves
  // only go right, so this settles.
  const auto rect = [this](const core::PropertyGraphNode& node) {
    auto body = bodyRect(node);
    body.moveTopLeft(QPointF(node.position.x, node.position.y));
    return body;
  };
  const auto passes = graph_.nodes.size() * graph_.nodes.size() + 1;
  for (std::size_t pass = 0; pass < passes; ++pass) {
    bool changed = false;
    for (auto& mover : graph_.nodes) {
      if (!moved.contains(mover.id.text())) continue;
      for (auto& other : graph_.nodes) {
        if (&other == &mover) continue;
        const auto mover_rect = rect(mover);
        const auto other_rect = rect(other);
        if (!mover_rect.adjusted(0, 0, gridSpacing, 0).intersects(other_rect)) continue;
        if (other_rect.left() >= mover_rect.left()) {
          other.position.x = mover_rect.right() + gridSpacing;
          moved.insert(other.id.text());
        } else {
          mover.position.x = other_rect.right() + gridSpacing;
        }
        changed = true;
      }
    }
    if (!changed) break;
  }
  syncCards();
}

QRectF NodeGraphCanvas::bodyRect(const core::PropertyGraphNode& node) const {
  if (const auto* card = nodeCard(node.id)) return card->sceneBodyRect();
  return NodeGraphNode::bodyRect(node);
}

std::optional<QPointF> NodeGraphCanvas::outputPosition(const core::PropertyGraphNode& node, std::string_view socket) const {
  if (const auto* card = nodeCard(node.id)) return card->outputPosition(socket);
  return {};
}

std::optional<QPointF> NodeGraphCanvas::inputPosition(const core::PropertyGraphNode& node, std::size_t port) const {
  if (const auto* card = nodeCard(node.id)) return card->inputPosition(port);
  return {};
}

NodeGraphCard* NodeGraphCanvas::interfaceDropTarget() const {
  if (!wire_ || !interfaceSocketRequested) return nullptr;
  auto* card = cardAt(cursor_); if (!card) return nullptr;
  using K = core::PropertyGraphNodeKind;
  if (wire_->origin && card->node().kind == K::group_input &&
      !outputAt(cursor_, 22, wire_->origin->node)) return card;
  if (!wire_->origin && wire_->source && card->node().kind == K::group_output &&
      !inputAt(cursor_, 22, wire_->source->node, true)) return card;
  return nullptr;
}

void NodeGraphCanvas::raiseCard(NodeGraphCard* card) {
  if (!card) return;
  raised_card_ = card->node().id;
  updateCardStacking();
}

void NodeGraphCanvas::updateCardStacking() {
  // Field focus/menu callbacks refresh retained cards. Keep the interaction
  // card in front until selection changes, without changing multi-edit targets.
  for (std::size_t i = 0; i < graph_.nodes.size(); ++i) {
    const auto& node = graph_.nodes[i];
    if (auto* card = nodeCard(node.id)) card->item()->setZValue(
        node.id == raised_card_ ? 2 * graph_.nodes.size() + 1 : i + (isSelected(node.id) ? graph_.nodes.size() : 0));
  }
  // The inline field editor sits just above its own card, never above every card:
  // a card dragged over it must cover its translucent rows.
  if (native_editor_) if (const auto* card = nodeCard(native_editor_->node()))
    native_editor_->setStackOrder(card->item()->zValue() + 0.5);
}

NodeGraphCard* NodeGraphCanvas::cardAt(QPointF point) const {
  for (auto* item : scene()->items(point)) for (auto& [id, card] : cards_)
    if (card.item() == item->topLevelItem() && card.sceneBodyRect().contains(point)) return &card;
  return nullptr;
}

bool NodeGraphCanvas::popupActive() const {
  const auto* proxy = dynamic_cast<QGraphicsProxyWidget*>(scene()->mouseGrabberItem());
  return proxy && proxy->widget() && proxy->widget()->windowType() == Qt::Popup;
}

bool NodeGraphCanvas::isSelected(const core::Uuid& id) const { return std::ranges::find(selected_, id) != selected_.end(); }

std::optional<GraphSocket> NodeGraphCanvas::inputAt(QPointF at, double radius, std::optional<core::Uuid> exclude, bool fields) const {
  // Field targets apply only to an existing wire drag; ordinary field clicks
  // still reach the retained editor. Respect the frontmost card when overlapped.
  if (fields) if (const auto* card = cardAt(at); card && card->node().id != exclude)
    for (std::size_t port = 0; port < card->inputPortCount(); ++port)
      if (const auto rect = card->inputFieldRect(port); rect && rect->contains(at)) return GraphSocket{card->node().id, port};
  std::optional<GraphSocket> closest;
  for (auto node = graph_.nodes.rbegin(); node != graph_.nodes.rend(); ++node)
    if (node->id != exclude)
    for (std::size_t port = 0, count = nodeCard(node->id) ? nodeCard(node->id)->inputPortCount() : core::graph_input_count(*node);
         port < count; ++port)
      if (const auto point = inputPosition(*node, port)) {
        const double distance = QLineF(at, *point).length() * transform().m11();
        if (distance <= radius) { radius = distance; closest = GraphSocket{node->id, port}; }
      }
  return closest;
}

std::optional<GraphOutput> NodeGraphCanvas::outputAt(QPointF at, double radius, std::optional<core::Uuid> exclude) const {
  std::optional<GraphOutput> closest;
  for (auto node = graph_.nodes.rbegin(); node != graph_.nodes.rend(); ++node)
    if (node->id != exclude && core::graph_node_type(node->kind)->has_output) {
      if (const auto* card = nodeCard(node->id)) for (const auto& socket : card->outputSockets())
        if (const auto point = card->outputPosition(socket)) {
          const double distance = QLineF(at, *point).length() * transform().m11();
          if (distance <= radius) { radius = distance; closest = GraphOutput{node->id, socket}; }
        }
    }
  return closest;
}

std::optional<GraphConnectionEdit> NodeGraphCanvas::wireAt(QPointF point) const {
  QPainterPathStroker stroke; stroke.setWidth(12 / transform().m11());
  for (const auto& node : graph_.nodes) for (std::size_t port = 0; port < core::graph_input_count(node); ++port)
    if (const auto source = sourceOf(node, port)) if (const auto* from = core::graph_node(graph_, source->node))
      if (const auto a = outputPosition(*from, source->socket))
        if (const auto b = nodeCard(node.id) ? nodeCard(node.id)->wirePosition(port) : inputPosition(node, port))
        if (stroke.createStroke(wirePath(*a, *b)).contains(point)) return GraphConnectionEdit{{node.id, port}, source};
  return {};
}

void NodeGraphCanvas::resetView() { resetTransform(); centerOn(viewport()->width() * .5 - 20, viewport()->height() * .5 - 20); }

void NodeGraphCanvas::repaintCanvas() { loop_zones_dirty_ = true; resetCachedContent(); viewport()->update(); }

void NodeGraphCanvas::selectionUpdated() { raised_card_ = {}; syncCards(); if (selectionChanged) selectionChanged(); repaintCanvas(); }

void NodeGraphCanvas::syncCards() { NodeGraphCanvasCards::sync(*this); }
void NodeGraphCanvas::recoverCardVisibility() {
  if (card_recovery_pending_) return;
  card_recovery_pending_ = true;
  QTimer::singleShot(0, this, [this] {
    card_recovery_pending_ = false;
    if (isVisible()) syncCards();
  });
}

QPainterPath NodeGraphCanvas::wirePath(QPointF a, QPointF b) {
  QPainterPath path(a); const double handle = std::max(45., std::abs(b.x() - a.x()) * .5);
  path.cubicTo(a + QPointF(handle, 0), b - QPointF(handle, 0), b);
  return path;
}

void NodeGraphCanvas::drawWire(QPainter& p, QPointF a, QPointF b, QColor color, bool dashed) {
  p.setPen(QPen(color, 2, dashed ? Qt::DashLine : Qt::SolidLine)); p.setBrush(Qt::NoBrush); p.drawPath(wirePath(a, b));
}

void NodeGraphCanvas::cancelGesture() {
  pointer_updates_.discard();
  if (panning_ && QWidget::mouseGrabber() == viewport()) viewport()->releaseMouse();
  if (dragging_) { graph_.nodes = start_nodes_; selected_ = start_selection_; }
  dragging_ = panning_ = moved_ = copy_drag_ = instance_drag_ = extract_drag_ = false; extraction_edits_.clear();
  wire_.reset(); marquee_.reset(); setInsertion({}); restoreGroups(); unsetCursor(); syncCards(); repaintCanvas();
}

std::optional<GraphOutput> NodeGraphCanvas::sourceOf(const core::PropertyGraphNode& node, std::size_t port) {
  if (const auto source = core::graph_input(node, port)) return GraphOutput{*source, std::string(core::graph_input_output(node, port))};
  return {};
}

}  // namespace vecto::ui::windows
