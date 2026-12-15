#include "node_graph_canvas_cards.hpp"
#include <QtCore/QTimer>
#include <algorithm>
#include "node_graph_canvas.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "node_graph_fx_rows.hpp"
#include "node_graph_fx_source_rows.hpp"
#include "node_graph_noise_rows.hpp"
#include "node_graph_socket_rows.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
void NodeGraphCanvasCards::invalidatePanEdges(NodeGraphCanvas& canvas, int dx, int dy) {
  const QRectF viewport = canvas.viewport()->rect();
  const auto transform = canvas.viewportTransform();
  const auto clipped = [&](QRectF rect) { return viewport.intersects(rect) && !viewport.contains(rect); };
  for (const auto& [id, card] : canvas.cards_) {
    if (!card.widget) continue;
    auto* proxy = card.widget->graphicsProxyWidget();
    if (!proxy || proxy->cacheMode() != QGraphicsItem::DeviceCoordinateCache) continue;
    const QRectF current = transform.mapRect(proxy->sceneBoundingRect()).toAlignedRect().adjusted(-1, -1, 1, 1);
    // Qt 6.8's partial device cache shifts old pixels by integer logical cacheIndent.
    // Purge the cached pixels/indent: update() alone still preserves scrollExposure's
    // shifted overlap. Reapplying the same mode purges Qt's cache without disabling it.
    if (clipped(current) || clipped(current.translated(-dx, -dy)))
      proxy->setCacheMode(QGraphicsItem::DeviceCoordinateCache);
  }
}

void NodeGraphCanvasCards::sync(NodeGraphCanvas& canvas) {
  MotionPathUiStageScope stage("node_cards.sync");
  auto& graph = canvas.graph_;
  auto& cards = canvas.cards_;
  bool wires_changed{};
  std::unordered_map<std::string, std::set<std::string>> connected_outputs;
  for (const auto& target : graph.nodes) {
    const auto count = core::graph_input_count(target);
    for (std::size_t port = 0; port < count; ++port)
      if (const auto source = core::graph_input(target, port))
        connected_outputs[source->text()].emplace(core::graph_input_output(target, port));
  }
  for (auto at = cards.begin(); at != cards.end();) {
    const auto* node = core::graph_node(graph, core::Uuid{at->first});
    const auto& previous = at->second.node();
    if (!node || core::graph_node_family(previous.kind) != core::graph_node_family(node->kind) || (previous.native_type != node->native_type && !core::graph_is_list(node->kind))) {
      if (canvas.native_editor_ && canvas.native_editor_->node() == previous.id) canvas.native_editor_->clear(true);
      delete at->second.item(); at = cards.erase(at); wires_changed = true;
    } else ++at;
  }
  // A Material graph is the one with a Surface Output.
  const bool material = std::ranges::any_of(graph.nodes, [](const core::PropertyGraphNode& node) {
    return node.kind == core::PropertyGraphNodeKind::shader_output;
  });
  for (const auto& node : graph.nodes) {
    auto& handle = cards[node.id.text()];
    if (!handle.item()) {
      wires_changed = true;
      if (painted_card_kind(node.kind)) {
        if (!canvas.row_painter_) canvas.row_painter_ = std::make_unique<NodeGraphRowPainter>(canvas);
        handle.painted = new NodeGraphPaintedCard(node, canvas, *canvas.row_painter_, canvas.card_cache_);
        canvas.scene()->addItem(handle.painted);
        handle.painted->geometryChanged = [&canvas] { canvas.repaintCanvas(); };
        QObject::connect(handle.painted, &QGraphicsObject::visibleChanged, &canvas, [&canvas, card = handle.painted] {
          if (!card->isVisible()) canvas.recoverCardVisibility();
        });
      } else {
        auto* card = handle.widget = new NodeGraphNode(node);
        auto* proxy = canvas.scene()->addWidget(card); proxy->setCacheMode(QGraphicsItem::DeviceCoordinateCache);
        card->installEventFilter(&canvas);
        card->geometryChanged = [&canvas] { canvas.repaintCanvas(); };
        if (canvas.nodeCreated) canvas.nodeCreated(card);
      }
    }
    handle.item()->setPos(node.position.x - NodeGraphNode::margin, node.position.y - NodeGraphNode::margin);
    QString diagnostic;
    for (const auto& item : canvas.diagnostics_) if (item.node == node.id) {
      if (!diagnostic.isEmpty()) diagnostic += '\n';
      diagnostic += QString::fromStdString(item.message);
    }
    auto* card = &handle;
    const auto& previous = card->node();
    const bool kind_changed = previous.kind != node.kind;
    wires_changed |= previous.position != node.position || previous.kind != node.kind || previous.inputs != node.inputs ||
        previous.input_outputs != node.input_outputs || previous.input_properties != node.input_properties || previous.reference != node.reference ||
        previous.loop_partner != node.loop_partner;
    if (card->painted) card->painted->setMaterialGraph(material);
    if (card->widget) card->widget->setMaterialGraph(material);
    card->setConnectedOutputs(std::move(connected_outputs[node.id.text()]));
    card->refresh(node, canvas.isSelected(node.id), canvas.frame_, canvas.fps_, std::move(diagnostic));
    if (card->widget && node.kind == core::PropertyGraphNodeKind::shader_image_texture)
      card->widget->setThumbnail(canvas.textureThumbnail ? canvas.textureThumbnail(node) : QImage{});
    if (card->painted && node_graph_socket_card(node.kind) && canvas.socketRows) {
      auto rows = canvas.socketRows(node);
      if (kind_changed || !card->painted->socketRows() || !card->painted->socketRows()->sameSchema(rows)) {
        // An FX setting row that stays keeps its editor: its own edit (a mode or family) only
        // adds or removes other rows, and clearing would delete the control inside its signal.
        const auto kept = [&] {
          const auto property = canvas.native_editor_->property();
          return property.starts_with(kNodeGraphFxRowPrefix) &&
                 std::ranges::any_of(rows.fx_rows, [&](const NodeGraphFxRow& row) { return row.spec.id == property && !row.driven; });
        };
        if (canvas.native_editor_ && canvas.native_editor_->node() == node.id &&
            (!core::graph_has_target(node.kind) || canvas.native_editor_->property() == "@outputs") && !kept())
          canvas.native_editor_->clear(true);
        card->painted->setSocketRows(std::move(rows)); wires_changed = true;
      }
    }
    handle.item()->show();
  }
  for (const auto& node : graph.nodes) {
    std::vector<QString> types(core::graph_input_count(node));
    for (std::size_t port = 0; port < types.size(); ++port) if (const auto source = canvas.sourceOf(node, port))
      if (const auto* card = canvas.nodeCard(source->node)) types[port] = card->outputType(source->socket);
    wires_changed |= canvas.nodeCard(node.id)->setConnectedInputTypes(std::move(types));
  }
  if (canvas.native_editor_ && canvas.native_editor_->control()) {
    if (const auto* card = canvas.nodeCard(canvas.native_editor_->node()); card && card->painted) {
      canvas.native_editor_->refreshNode(card->node());
      for (const auto& [socket, value] : card->painted->inspections()) canvas.native_editor_->setInspection(socket, value);
    }
  }
  placeEditor(canvas);
  canvas.updateCardStacking();
  if (wires_changed) canvas.repaintCanvas();
}

bool NodeGraphCanvasCards::placeEditor(NodeGraphCanvas& canvas) {
  if (!canvas.native_editor_ || !canvas.native_editor_->control()) return false;
  const auto* card = canvas.nodeCard(canvas.native_editor_->node());
  if (!card || !card->painted) return false;
  const auto* row = card->painted->row(canvas.native_editor_->property());
  const auto rect = canvas.native_editor_->property() == "@profiles" ? card->painted->profileRect()
                    : row && row->visible                             ? row->rect
                                                                      : QRectF{};
  canvas.native_editor_->setRect(rect.isEmpty() ? rect : card->painted->mapRectToScene(rect));
  return !rect.isEmpty();
}

QJsonObject NodeGraphCanvasCards::diagnostics(const NodeGraphCanvas& canvas) {
  int painted{}, proxies{}, native_proxies{};
  NodeGraphPaintedCard::Observations total;
  for (const auto& [id, card] : canvas.cards_) {
    if (card.widget) { ++proxies; native_proxies += painted_native_card(card.node().kind); }
    if (!card.painted) continue;
    ++painted; const auto& o = card.painted->observations;
    total.row_samples += o.row_samples; total.row_changes += o.row_changes; total.row_rebinds += o.row_rebinds;
    total.direct_samples += o.direct_samples;
    total.paints += o.paints; total.cache_hits += o.cache_hits; total.cache_updates += o.cache_updates;
    total.full_redraws += o.full_redraws; total.row_paints += o.row_paints;
  }
  return {{"painted_cards", painted}, {"proxy_cards", proxies}, {"native_proxy_cards", native_proxies},
      {"viewport_paints", double(canvas.paint_events_)}, {"viewport_damage_rects", double(canvas.damage_rects_)},
      {"viewport_damage_logical_pixels", double(canvas.damage_pixels_)},
      {"full_viewport_paints", double(canvas.full_viewport_paints_)}, {"background_wire_paints", double(canvas.background_paints_)},
      {"live_native_editor", canvas.native_editor_ && canvas.native_editor_->control()},
      {"row_samples", double(total.row_samples)}, {"row_changes", double(total.row_changes)}, {"row_rebinds", double(total.row_rebinds)},
      {"direct_samples", double(total.direct_samples)},
      {"paints", double(total.paints)}, {"cache_hits", double(total.cache_hits)}, {"cache_updates", double(total.cache_updates)},
      {"full_redraws", double(total.full_redraws)}, {"row_paints", double(total.row_paints)}};
}

void NodeGraphCanvasCards::configure(NodeGraphCanvas& canvas, core::EditorServices& editor,
    std::function<NodeGraphNativeRow::Addresses(const core::Uuid&)> addresses,
    std::function<void()> changed, std::function<void(QString)> failed) {
  canvas.native_editor_ = new NodeGraphCardEditor(canvas, editor, std::move(changed), std::move(failed));
  canvas.socketRows = [&editor](const auto& node) { return node_graph_socket_rows(editor.session.document(), node); };
  canvas.native_editor_->tab = [&canvas](bool backwards) { return tab(canvas, backwards); };
  canvas.native_editor_->activeChanged = [&canvas](const core::Uuid& node, std::string_view property) {
    if (const auto* card = canvas.nodeCard(node); card && card->painted) card->painted->setEditorProperty(property);
    // Every activation (hover included) stacks the editor just above its card. A new
    // editor proxy starts at z 0, below the opaque card body, which would hide its rows.
    canvas.updateCardStacking();
  };
  canvas.native_editor_->presentationChanged = [&canvas] {
    if (canvas.row_painter_) canvas.row_painter_->invalidateTheme();
    for (const auto& [id, card] : canvas.cards_) { (void)id; if (card.painted) card.painted->invalidate(); }
  };
  canvas.native_editor_->bindingFor = [&canvas, &editor, addresses = std::move(addresses)](const core::Uuid& id, std::string_view property) -> std::optional<NodeGraphCardEditor::Binding> {
    const auto* card = canvas.nodeCard(id);
    if (!card || !card->painted || property.starts_with(kNodeGraphNoiseGroupPrefix) || property.starts_with(kNodeGraphNoiseLinkedPrefix)) return {};
    const auto* row = card->painted->row(property);
    const auto type = core::graph_native_type(card->node());
    NodeGraphCardEditor::Binding binding;
    binding.node = card->node(); binding.type_label = type ? type->label : card->node().kind == core::PropertyGraphNodeKind::noise ? "Noise" :
        core::graph_family_label(card->node().kind);
    binding.addresses = [resolve = addresses(card->node().id)](std::string_view field) { return resolve(field == "direction" ? "mode" : field); };
    if (property == "@reference") {
      binding.reference = true;
      binding.reference_changed = [&canvas, id](auto reference) { if (canvas.referenceChanged) canvas.referenceChanged(id, reference); };
      binding.reference_name = [&editor](const auto& target) { return QString::fromStdString(std::string(editor.session.displayed_document().name_of(target))); };
      binding.reference_sample = [&canvas](QPoint point) { return object_reference_at_canvas(&canvas, point); };
    } else if (card->painted->socketRows() && node_graph_fx_source_of(card->painted->socketRows()->fx_rows, property)) {
      // An FX source row (MAT-010b): the reference editor in its FX source form.
      binding.reference = true;
      binding.reference_sample = [&canvas](QPoint point) { return object_reference_at_canvas(&canvas, point); };
      binding.source_state = [&canvas, id, row = std::string(property)]() -> std::optional<NodeGraphCardEditor::Binding::SourceState> {
        const auto* card = canvas.nodeCard(id);
        const auto* source = card && card->painted && card->painted->socketRows()
            ? node_graph_fx_source_of(card->painted->socketRows()->fx_rows, row) : nullptr;
        if (!source) return std::nullopt;
        return NodeGraphCardEditor::Binding::SourceState{QString::fromStdString(source->spec.label), source->source_value,
            QString::fromStdString(source->source_name), QString::fromStdString(source->source_resolved)};
      };
      binding.source_changed = [&editor, addresses = binding.addresses, row = std::string(property)](std::optional<core::Uuid> value) {
        return node_graph_fx_set_source(editor, addresses(row), row, value);
      };
    } else if (property == "@track") {
      binding.track_factory = [&canvas, id] { return canvas.trackEditor ? canvas.trackEditor(id) : nullptr; };
    } else if (property == "@outputs") {
      binding.outputs = true; binding.property_view = card->painted->propertyView();
      binding.property_specs = card->painted->socketRows()->properties;
      binding.connected_outputs = card->painted->connectedOutputs(); binding.inspections = card->painted->inspections();
      binding.save_property_view = [&canvas, painted = QPointer<NodeGraphPaintedCard>(card->painted)](auto view) {
        if (!painted) return;
        painted->setPropertyView(std::move(view));
        if (canvas.native_editor_->node() == painted->node().id && canvas.native_editor_->property() == "@outputs")
          canvas.native_editor_->setRect(painted->mapRectToScene(painted->row("@outputs")->rect));
      };
    }
    if (property == "@ramp") binding.widget_factory = [&canvas, id] { return canvas.rampEditor ? canvas.rampEditor(id) : nullptr; };
    if (property == kNodeGraphDataCell) binding.widget_factory = [&canvas, id] { return canvas.dataEditor ? canvas.dataEditor(id) : nullptr; };
    if (property == kNodeGraphNoiseRemap) binding.widget_factory = [&canvas, id] { return canvas.noiseRemapEditor ? canvas.noiseRemapEditor(id) : nullptr; };
    if (property.starts_with("noise.")) binding.apply = [&canvas, id, field = std::string(property)](const core::AnimationValue& value) {
      const auto patch = node_graph_noise_patch(field, value);
      if (!patch || !canvas.noiseEdit) return core::ActionResult{false, "Invalid noise value"};
      return canvas.noiseEdit(id, *patch);
    };
    if (property == "@geometry-property") binding.schema_changed = [&canvas, id](int value) {
      // The live row may retire after the popup closes; the canvas owns the queued command.
      QTimer::singleShot(0, &canvas, [&canvas, id, value] { if (canvas.schemaPropertyChanged) canvas.schemaPropertyChanged(id, value); });
    };
    if (node_graph_image_structure_row(property))
      binding.schema_changed = [&canvas, id, row = std::string(property)](int value) {
        QTimer::singleShot(0, &canvas, [&canvas, id, row, value] { if (canvas.imageOutputChanged) canvas.imageOutputChanged(id, row, value); });
      };
    if (property == kNodeGraphRasterizeAttributeName)
      binding.structure_text = [&canvas, id](const std::string& text) {
        QTimer::singleShot(0, &canvas, [&canvas, id, text] { if (canvas.attributeNameChanged) canvas.attributeNameChanged(id, text); });
      };
    if (property == "@ramp" && !card->painted->rampRect().isEmpty()) {
      // The ramp editor opens in place, taller than the bar it replaces.
      binding.rect = card->painted->mapRectToScene(card->painted->rampRect().adjusted(0, 0, 0, 170));
      return binding;
    }
    if (row && row->visible) { binding.spec = row->spec; binding.rect = card->painted->mapRectToScene(row->rect); binding.help = card->painted->fieldHelp(*row); }
    else if (property == "@profiles" && !card->painted->profileRect().isEmpty()) {
      binding.profile = true; binding.rect = card->painted->mapRectToScene(card->painted->profileRect());
      binding.profile_view = card->painted->profileView();
      binding.save_profile_view = [card = QPointer<NodeGraphPaintedCard>(card->painted), &editor](auto state) {
        if (card) card->setProfileView(std::move(state), editor);
      };
    } else return {};
    return binding;
  };
  canvas.native_editor_->resolve = [&canvas](QPointF scene) -> std::optional<NodeGraphCardEditor::Binding> {
    if (canvas.panning_ || canvas.dragging_ || canvas.wire_ || canvas.inputAt(scene) || canvas.outputAt(scene) || canvas.popupActive()) return {};
    const auto* card = canvas.cardAt(scene);
    if (!card || !card->painted) return {};
    const auto* row = card->painted->rowAt(scene);
    const auto local = card->painted->mapFromScene(scene);
    if (!row && card->painted->rampRect().contains(local)) return canvas.native_editor_->bindingFor(card->node().id, "@ramp");
    if (!row && !card->painted->profileRect().contains(local)) return {};
    return canvas.native_editor_->bindingFor(card->node().id, row ? std::string_view(row->spec.id) : "@profiles");
  };
}
QWidget* NodeGraphCanvasCards::activate(NodeGraphCanvas& canvas, const core::Uuid& node, std::string_view property, bool focus) {
  const auto* card = canvas.nodeCard(node);
  if (!card || !card->painted || !canvas.native_editor_) return nullptr;
  const auto* row = card->painted->row(property);
  const auto rect = property == "@profiles" ? card->painted->profileRect() : row && row->visible ? row->rect : QRectF{};
  if (rect.isEmpty()) return nullptr;
  const auto binding = canvas.native_editor_->bindingFor(node, property);
  if (!binding || !canvas.native_editor_->activate(*binding, focus)) return nullptr;
  if (focus) { canvas.raiseCard(canvas.nodeCard(node)); canvas.ensureVisible(card->painted->mapRectToScene(rect), 12, 12); }
  return canvas.native_editor_->row() ? canvas.native_editor_->row()->field() : canvas.native_editor_->control();
}
bool NodeGraphCanvasCards::tab(NodeGraphCanvas& canvas, bool backwards) {
  if (!canvas.native_editor_) return false;
  std::vector<std::pair<core::Uuid, std::string>> fields;
  for (const auto& node : canvas.graph_.nodes) if (const auto* card = canvas.nodeCard(node.id); card && card->painted) {
    for (const auto& row : card->painted->rows()) if (row.visible && row.enabled) fields.emplace_back(node.id, row.spec.id);
    if (!card->painted->profileRect().isEmpty()) fields.emplace_back(node.id, "@profiles");
  }
  if (fields.empty()) return false;
  const auto current = std::pair{canvas.native_editor_->node(), canvas.native_editor_->property()};
  const auto found = std::ranges::find(fields, current);
  auto index = found == fields.end() ? (backwards ? 0 : -1) : static_cast<int>(found - fields.begin());
  index = (index + (backwards ? -1 : 1) + static_cast<int>(fields.size())) % static_cast<int>(fields.size());
  return activate(canvas, fields[index].first, fields[index].second, true) != nullptr;
}
}
