#include "vecto/core/gradient_color.hpp"
#include <QtGui/QLinearGradient>
#include "node_graph_painted_card.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "node_graph_vector_controls.hpp"
#include "vecto/core/node_presets.hpp"
#include "node_graph_card_paint.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "node_graph_node.hpp"
#include "node_graph_reference_controls.hpp"
#include "../numeric_field_paint.hpp"
#include "ui_theme_palette.hpp"
#include "spline_profile_paint.hpp"
#include "node_graph_list_rows.hpp"
#include "node_graph_fx_rows.hpp"
#include "node_graph_fx_source_rows.hpp"
#include "color_picker_support.hpp"
#include "node_graph_node_attributes.hpp"
#include "data_cell_fields.hpp"
#include "data_source_ui.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "node_graph_preferences.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include <QtCore/QLocale>
#include <QtWidgets/QStyleOptionGraphicsItem>
#include <QtWidgets/QStyleOptionSpinBox>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
bool painted_native_card(core::PropertyGraphNodeKind kind) {
  return kind == core::PropertyGraphNodeKind::primitive || kind == core::PropertyGraphNodeKind::field || core::graph_is_list(kind) ||
      core::graph_geometry_input_count(kind) != 0;
}
NodeGraphPaintedCard::NodeGraphPaintedCard(const core::PropertyGraphNode& node, QWidget& theme, NodeGraphRowPainter& painter,
    std::shared_ptr<NodeGraphCardCache> cache)
    : row_painter_(painter), node_(node), theme_(theme), cache_(std::move(cache)) {
  setAcceptedMouseButtons(Qt::NoButton);
  setFlag(ItemUsesExtendedStyleOption);
  if (const auto* reference = core::graph_modifier_reference(node)) {
    Row row; row.spec = {"@reference", std::string(reference->label), std::string{}}; row.enabled = true; rows_.push_back(std::move(row));
  }
  for (auto& field : node_graph_card_fields(node)) {
    Row row; row.spec = std::move(field.spec); row.port = field.port; rows_.push_back(std::move(row));
  }
  compact_ = graph_node_card_compact(node.kind) && !node_card_shows_settings(node);
  layoutRows(node);
}
QRectF NodeGraphPaintedCard::boundingRect() const { return {0, 0, cardWidth(), height_ + 16}; }
QString NodeGraphPaintedCard::title() const { return node_graph_card_title(node_); }
QRectF NodeGraphPaintedCard::sceneBodyRect() const { return mapRectToScene({8, 8, cardWidth() - 16, height_}); }
const NodeGraphPaintedCard::Row* NodeGraphPaintedCard::rowAt(QPointF scene) const {
  const auto local = mapFromScene(scene);
  for (const auto& row : rows_) if (row.visible && row.rect.contains(local)) return &row;
  return nullptr;
}
const NodeGraphPaintedCard::Row* NodeGraphPaintedCard::row(std::string_view property) const {
  for (const auto& row : rows_) if (row.spec.id == property) return &row;
  return nullptr;
}
bool NodeGraphPaintedCard::fieldAt(QPointF local) const {
  return rowAt(mapToScene(local)) != nullptr || profile_rect_.contains(local) || ramp_rect_.contains(local);
}
std::optional<QRectF> NodeGraphPaintedCard::inputFieldRect(std::size_t port) const {
  if (port < input_rects_.size() && !input_rects_[port].isEmpty()) return mapRectToScene(input_rects_[port]);
  return {};
}
std::optional<QPointF> NodeGraphPaintedCard::inputPosition(std::size_t port) const {
  if (const auto rect = inputFieldRect(port)) return QPointF(sceneBodyRect().left(), rect->center().y());
  return {};
}
NodeGraphCardTab NodeGraphPaintedCard::tab() const {
  if (!hasFieldsTab()) return NodeGraphCardTab::node;
  return spring_fields_ ? NodeGraphCardTab::fields : tab_;
}
void NodeGraphPaintedCard::setTab(NodeGraphCardTab tab) {
  const auto before = this->tab();
  tab_ = tab;
  spring_fields_ = false;
  if (this->tab() == before) return;
  layout_kind_.reset(); layoutRows(node_); invalidate();
}
void NodeGraphPaintedCard::springFields(bool active) {
  if (spring_fields_ == active || (active && !hasFieldsTab())) return;
  const auto before = tab();
  spring_fields_ = active;
  if (tab() != before) { layout_kind_.reset(); layoutRows(node_); }
  invalidate();
}
std::optional<NodeGraphCardTab> NodeGraphPaintedCard::tabAt(QPointF scene) const {
  if (!hasFieldsTab()) return {};
  const auto local = mapFromScene(scene);
  const QRectF body(8, 8, cardWidth() - 16, height_);
  for (const auto tab : {NodeGraphCardTab::node, NodeGraphCardTab::fields})
    // The hit area pads the glyph so a pen tap need not land on it exactly.
    if (node_graph_card_tab_rect(body, tab).adjusted(-3, -5, 3, 5).contains(local)) return tab;
  return {};
}
QString NodeGraphPaintedCard::tabHelp(QPointF scene) const {
  const auto hit = tabAt(scene);
  if (!hit) return {};
  return attribute_tooltip(*hit == NodeGraphCardTab::node ? QStringLiteral("NodeGraphCardNodeTab") : QStringLiteral("NodeGraphCardFieldsTab"));
}
std::vector<std::size_t> NodeGraphPaintedCard::fieldPorts() const {
  if (socket_rows_) return socket_rows_->field_ports;
  std::vector<std::size_t> ports;
  for (const auto& socket : field_sockets_) ports.push_back(socket.port);
  return ports;
}
const core::GraphFxFieldSocket* NodeGraphPaintedCard::fieldSocket(std::size_t port) const {
  const auto found = std::ranges::find(field_sockets_, port, &core::GraphFxFieldSocket::port);
  return found == field_sockets_.end() ? nullptr : &*found;
}
std::optional<QPointF> NodeGraphPaintedCard::wirePosition(std::size_t port) const {
  if (const auto position = inputPosition(port)) return position;
  if (!hasFieldsTab()) return {};
  if (socket_rows_ ? port >= socket_rows_->inputs.size() || socket_rows_->inputs[port].name.empty()
                   : port >= inputPortCount()) return {};
  // A socket the other tab shows: the wire ends on the card's left edge level with the
  // header and its tab icons (wires draw under cards, so it cannot reach the icon itself).
  const auto icon = node_graph_card_tab_rect(QRectF(8, 8, cardWidth() - 16, height_), NodeGraphCardTab::node);
  return mapToScene(QPointF(8, icon.center().y()));
}
std::size_t NodeGraphPaintedCard::inputPortCount() const {
  auto count = std::max(core::graph_input_count(node_), socket_rows_ ? socket_rows_->inputs.size() : std::size_t{});
  for (const auto& socket : field_sockets_) count = std::max(count, socket.port + 1);
  return count;
}
std::optional<QPointF> NodeGraphPaintedCard::outputPosition(std::string_view socket) const {
  if (socket_rows_ && node_.kind != core::PropertyGraphNodeKind::set_point_position) {
    for (std::size_t i = 0; i < socket_rows_->outputs.size(); ++i)
      if (node_graph_output_socket(node_, socket_rows_->outputs[i]) == socket && !output_rects_[i].isEmpty())
        return mapToScene(QPointF(cardWidth() - 8, output_rects_[i].center().y()));
    return {};
  }
  if (!socket.empty() || !core::graph_node_type(node_.kind)->has_output) return {};
  return mapToScene(QPointF(228, output_row_shared_ ? 57 : 54));
}
std::vector<std::string> NodeGraphPaintedCard::outputSockets() const {
  std::vector<std::string> result;
  if (socket_rows_ && node_.kind != core::PropertyGraphNodeKind::set_point_position) {
    for (const auto& socket : socket_rows_->outputs) result.push_back(node_graph_output_socket(node_, socket));
  }
  else if (outputPosition()) result.emplace_back();
  return result;
}
QString NodeGraphPaintedCard::inputType(std::size_t port) const {
  if (material_graph_ && node_.kind == core::PropertyGraphNodeKind::noise && port < kNodeGraphMaterialNoiseVectorPorts) return "Vector3";
  if (core::graph_has_target(node_.kind) && socket_rows_) return graph_input_type(node_, port, socket_rows_->properties);
  return socket_rows_ && port < socket_rows_->inputs.size() ?
      QString::fromUtf8(core::graph_socket_type_name(socket_rows_->inputs[port].type).data()) : graph_input_type(node_, port);
}
QString NodeGraphPaintedCard::inputSocketType(std::size_t port) const {
  return port < input_types_.size() && !input_types_[port].isEmpty() ? input_types_[port] : inputType(port);
}
QString NodeGraphPaintedCard::outputType(std::string_view socket) const {
  if (core::graph_has_target(node_.kind) && socket_rows_) return graph_output_type(node_, socket_rows_->properties, socket, inspection_);
  if (socket_rows_) for (const auto& spec : socket_rows_->outputs)
    if (node_graph_output_socket(node_, spec) == socket) return QString::fromUtf8(core::graph_socket_type_name(spec.type).data());
  return graph_output_type(node_, {}, socket, inspection_);
}
QString NodeGraphPaintedCard::inputSocketHelp(std::size_t port) const {
  // A Primitive, Bend, deformer Modifier or Generate card's Field socket (MAT-012).
  if (const auto* socket = fieldSocket(port)) {
    const auto help = node_.kind == core::PropertyGraphNodeKind::primitive ? QStringLiteral("NodeGraphPrimitiveFieldSocket")
        : core::graph_generate_field_kind(node_) ? QStringLiteral("NodeGraphGenerateFieldSocket")
                                                 : QStringLiteral("NodeGraphDeformerFieldSocket");
    return "<p>Field: " + QString::fromStdString(socket->label).toHtmlEscaped() + "<br>" +
        attribute_tooltip(help).toHtmlEscaped() + "</p>";
  }
  if (node_.kind == core::PropertyGraphNodeKind::field && port == 0)
    return "<p>" + attribute_tooltip(QStringLiteral("NodeGraphFieldDataInput")).toHtmlEscaped() + "</p>";
  if (material_graph_ && node_.kind == core::PropertyGraphNodeKind::noise && port < kNodeGraphMaterialNoiseVectorPorts)
    return "<p>Vector3<br>" + attribute_tooltip(node_graph_material_noise_socket_help(port)).toHtmlEscaped() + "</p>";
  // Surface Output's Normal and Coat Normal sockets carry no value row: their help is the socket's.
  if (node_.kind == core::PropertyGraphNodeKind::shader_output && port < core::graph_native_input_count(node_.kind) &&
      port < node_.input_properties.size()) {
    return "<p>Vector3<br>" + attribute_tooltip(QString::fromStdString(node_.input_properties[port])).toHtmlEscaped() +
        "</p>";
  }
  if (const auto* socket = core::graph_set_appearance_socket(node_.kind, port)) {
    const auto text = [](std::string_view value) {
      return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
    };
    return "<p>" + text(socket->type) + "<br>" + attribute_tooltip(text(socket->help)).toHtmlEscaped() + "</p>";
  }
  if (core::graph_modifier_image_input(node_, port))
    return "<p>Image<br>" + attribute_tooltip(QStringLiteral("NodeGraphImageTraceImage")).toHtmlEscaped() + "</p>";
  if (!core::fx_graph_node_kind(node_.kind) || !socket_rows_ || port >= socket_rows_->inputs.size()) return {};
  // Rich text, so Qt wraps the description instead of drawing one long line.
  const auto& socket = socket_rows_->inputs[port];
  const auto type = QString::fromUtf8(core::graph_socket_type_name(socket.type).data());
  return "<p>" + (socket_rows_->mask_input == port ? "Mask (" + type + ")" : type).toHtmlEscaped() + "<br>" +
      QString::fromStdString(socket.description).toHtmlEscaped() + "</p>";
}
QString NodeGraphPaintedCard::outputSocketHelp(std::string_view socket) const {
  if (!socket_rows_) return {};
  for (const auto& spec : socket_rows_->outputs) {
    if (spec.description.empty() || node_graph_output_socket(node_, spec) != socket) continue;
    // Rich text, so Qt wraps the description instead of drawing one long line.
    return "<p>" + outputType(socket).toHtmlEscaped() + "<br>" + QString::fromStdString(spec.description).toHtmlEscaped() + "</p>";
  }
  return {};
}
QString NodeGraphPaintedCard::fieldHelp(const Row& row) const {
  if (node_graph_fx_card_row(row.spec.id)) return node_graph_fx_help(row.spec.id);
  if (const auto port = material_graph_ ? node_graph_material_noise_socket(row.spec.id) : std::nullopt)
    return attribute_tooltip(node_graph_material_noise_socket_help(*port));
  if (socket_rows_ && row.port && *row.port < socket_rows_->inputs.size()) return node_graph_socket_help(socket_rows_->inputs[*row.port]);
  if (row.spec.id == "@geometry-property") return "Choose the property to read. This changes the output socket schema.";
  if (row.spec.id == kNodeGraphDataCell) return attribute_tooltip(QStringLiteral("data.node.cell"));
  if (node_graph_image_structure_row(row.spec.id)) return node_graph_image_structure_help(row.spec.id);
  if (const auto* reference = core::graph_modifier_reference(node_); reference && row.spec.id == "@reference")
    return reference->role == core::GraphModifierReferenceRole::image
        ? "Pick the Image object to trace when nothing is wired into the Image input. Editing or replacing that "
          "image re-traces this node."
        : "Pick a Curve Follow Rig Binding object. This node bends its geometry along that binding's Bones as they pose.";
  return {};
}
void NodeGraphPaintedCard::setSocketRows(NodeGraphSocketRows presentation) {
  socket_rows_ = std::move(presentation); rows_.clear(); address_key_.clear();
  for (auto& [spec, port] : node_graph_socket_card_rows(node_, *socket_rows_)) {
    Row row; row.spec = std::move(spec); row.port = port;
    row.enabled = row.spec.id == "@reference" || row.spec.id == "@track" || row.spec.id == "@outputs";
    rows_.push_back(std::move(row));
  }
  layout_kind_.reset(); layoutRows(node_); invalidate();
}
void NodeGraphPaintedCard::setMaterialGraph(bool material) {
  if (material_graph_ == material) return;
  material_graph_ = material; layout_kind_.reset(); layoutRows(node_); invalidate();
}
void NodeGraphPaintedCard::setPropertyView(NodeGraphPropertyView view) {
  if (property_view_ == view) return;
  property_view_ = std::move(view); layout_kind_.reset(); layoutRows(node_);
}
bool NodeGraphPaintedCard::toggleGroup(QPointF scene) {
  // A compact list card keeps its item headers as captions: their settings are in Attributes.
  if (compact_) return false;
  const auto* hit = rowAt(scene);
  // Noise and list groups, and an FX card's sections (MAT-010b).
  const bool folds = node_.kind == core::PropertyGraphNodeKind::noise || core::graph_is_list(node_.kind) ||
      (hit && hit->spec.id.starts_with(kNodeGraphFxSectionPrefix));
  if (!folds || !hit || !hit->spec.id.starts_with(kNodeGraphNoiseGroupPrefix) || hit->spec.id == kNodeGraphListAdd) return false;
  setPropertyView(node_graph_noise_toggle(property_view_, std::string_view(hit->spec.id).substr(kNodeGraphNoiseGroupPrefix.size())));
  return true;
}
void NodeGraphPaintedCard::previewInput(std::optional<std::size_t> port) {
  if (node_.kind == core::PropertyGraphNodeKind::noise) setPropertyView(node_graph_noise_preview(property_view_, port));
}
// An FX card's settings while Node settings is On nodes (MAT-010b): section headers fold like
// Noise groups. Rows that stay keep their bindings across folds.
double NodeGraphPaintedCard::layoutFxRows(double y, bool hidden) {
  const auto model = socket_rows_ ? node_graph_fx_card_rows(socket_rows_->fx_rows, property_view_)
                                  : std::vector<NodeGraphNoiseRow>{};
  std::vector<Row> rows, previous;
  for (auto& row : rows_) (node_graph_fx_card_row(row.spec.id) ? previous : rows).push_back(std::move(row));
  bool rebind{};
  // The last section header shown: a driven setting in a folded section wires to it.
  QRectF header;
  for (const auto& item : model) {
    const auto at = std::ranges::find(previous, item.spec.id, [](const Row& row) -> const std::string& { return row.spec.id; });
    Row row = at != previous.end() ? std::move(*at) : Row{};
    rebind |= at == previous.end() && item.spec.id.starts_with(kNodeGraphFxRowPrefix);
    row.spec = item.spec;
    row.port = item.port;
    const bool shown = item.shown && !hidden;
    // A driven setting shows its socket, captioned with the setting's name, in the row's place.
    const bool driven = item.port && core::graph_input(node_, *item.port);
    row.visible = shown && !driven;
    row.listed = true;
    // A source row is the Object Properties card's picker plus the line naming what the FX reads.
    const bool source = socket_rows_ && node_graph_fx_source_of(socket_rows_->fx_rows, item.spec.id);
    const double height = item.kind == NodeGraphNoiseRow::Kind::group ? 24 : source ? node_graph_fx_source_height() : 34;
    const double indent = 10. * item.depth;
    row.rect = shown ? QRectF(20 + indent, y, 196 - indent, height) : QRectF{};
    if (shown) y += height + 6;
    if (shown && item.kind == NodeGraphNoiseRow::Kind::group) header = row.rect;
    if (row.port && *row.port < input_rects_.size()) input_rects_[*row.port] = shown ? row.rect : driven && !hidden ? header : QRectF{};
    rows.push_back(std::move(row));
  }
  rows_ = std::move(rows);
  // New setting rows have no addresses yet; the next value refresh binds them.
  if (rebind) address_key_.clear();
  return y;
}
void NodeGraphPaintedCard::layoutNoiseRows(const core::PropertyGraphNode& effective) {
  const bool list = core::graph_is_list(node_.kind);
  const auto model = list ? node_graph_list_rows(effective, property_view_)
                         : node_graph_noise_rows(effective, property_view_, material_graph_);
  std::vector<Row> rows; rows.reserve(model.size());
  bool changed = model.size() != rows_.size(), rebind{};
  double y = 64;
  input_rects_.assign(list ? core::graph_input_count(effective) : core::kGraphNoiseInputCount, {}); noise_groups_.clear();
  for (std::size_t index = 0; index < model.size(); ++index) {
    const auto& item = model[index];
    const auto previous = std::ranges::find(rows_, item.spec.id, [](const Row& row) { return row.spec.id; });
    Row row = previous != rows_.end() ? std::move(*previous) : Row{};
    rebind |= previous == rows_.end();
    changed |= index >= rows_.size() || previous != rows_.begin() + std::ptrdiff_t(index);
    row.spec = item.spec; row.port = item.port;
    using Kind = NodeGraphNoiseRow::Kind;
    // A compact card (settings In Attributes) keeps a list's items, their Field sockets and Add,
    // and a wired setting's socket, captioned; the other rows move to Attributes.
    const bool wired = item.port && core::graph_input(effective, *item.port);
    // A Material graph's Position, Offset, Rotation and Scale sockets stay reachable on a compact
    // card, wired or not.
    const bool caption = compact_ && ((item.kind == Kind::field && wired) || item.spec.id == kNodeGraphNoisePosition ||
        (material_graph_ && node_graph_material_noise_socket(item.spec.id)));
    const bool shown = compact_ ? list && (item.kind == Kind::group || item.kind == Kind::linked) : item.shown;
    // The summary: a Noise card's Family and Scale, or each list item setting.
    row.listed = compact_ && item.kind == Kind::field && !wired &&
        (list ? item.shown : row.spec.id == "noise.family" || row.spec.id == "noise.frequency");
    const double height = caption ? 30 : item.kind == Kind::group ? 24 : item.kind == Kind::linked ? 28 : item.kind == Kind::remap ? 96 : 34;
    const double indent = compact_ ? 0 : 10. * item.depth;
    const QRectF rect(20 + indent, y, 196 - indent, height);
    changed |= row.visible != shown || ((shown || caption) && row.rect != rect);
    row.visible = shown;
    if (caption) {
      row.rect = rect; y += height + 6;
      if (*row.port < input_rects_.size()) input_rects_[*row.port] = rect;
    } else if (shown) {
      row.rect = rect; y += height + 6;
      if (row.port && *row.port < input_rects_.size()) input_rects_[*row.port] = rect;
      for (auto& [path, bounds] : noise_groups_)
        if (item.group == path || item.group.starts_with(path + "/")) bounds |= rect;
      if (item.kind == Kind::group) noise_groups_.emplace_back(item.spec.id.substr(kNodeGraphNoiseGroupPrefix.size()), rect);
    }
    rows.push_back(std::move(row));
  }
  rows_ = std::move(rows);
  // New rows have no addresses yet; force the next value refresh to bind every row.
  if (rebind) address_key_.clear();
  if (height_ != y + 6) { prepareGeometryChange(); height_ = y + 6; changed = true; }
  if (changed) { invalidate(); if (geometryChanged) geometryChanged(); }
}
void NodeGraphPaintedCard::hoverConnection(std::optional<QPointF> point) {
  if (node_.kind == core::PropertyGraphNodeKind::noise) {
    setPropertyView(node_graph_noise_hover(property_view_, noise_groups_, point ? std::optional{mapFromScene(*point)} : std::nullopt));
    return;
  }
  if (!core::graph_has_target(node_.kind) || !socket_rows_) return;
  auto& probe = row_painter_.propertyProbe(node_, connected_outputs_, property_view_, cardWidth() - 40, socket_rows_->properties);
  probe.hoverConnection(point ? std::optional{mapFromScene(*point) - row("@outputs")->rect.topLeft()} : std::nullopt);
  setPropertyView(probe.viewState());
}
bool NodeGraphPaintedCard::setConnectedInputTypes(std::vector<QString> types) {
  if (input_types_ == types) return false;
  input_types_ = std::move(types); invalidate(); return true;
}
void NodeGraphPaintedCard::setConnectedOutputs(std::set<std::string> outputs) {
  if (connected_outputs_ == outputs) return;
  connected_outputs_ = std::move(outputs); damage({cardWidth() - 20, 40, 20, height_});
  if (core::graph_has_target(node_.kind)) { layout_kind_.reset(); layoutRows(node_); }
}
void NodeGraphPaintedCard::setInspection(std::optional<core::GraphValue> value, std::string_view socket) {
  if (core::graph_has_target(node_.kind)) { inspections_[std::string(socket)] = std::move(value); return; }
  if (inspection_ == value) return;
  const auto previous_type = outputType();
  inspection_ = std::move(value);
  const auto text = node_graph_card_output_text(node_, inspection_, frame_, fps_);
  // Geometry identities change throughout evaluation, but their card summary may not.
  // Retain the new inspection value while invalidating only its visible presentation.
  if (inspection_text_ != text || previous_type != outputType()) {
    inspection_text_ = text; damage({8, 36, 228, 36});
  }
}
void NodeGraphPaintedCard::layoutRows(const core::PropertyGraphNode& effective) {
  // List item order lives in the schema, so list cards always relayout.
  if (!core::graph_is_list(node_.kind) && layout_kind_ == effective.kind && layout_values_ == effective.native_values &&
      layout_inputs_ == effective.inputs && layout_noise_ == effective.noise) return;
  layout_kind_ = effective.kind; layout_values_ = effective.native_values; layout_inputs_ = effective.inputs; layout_noise_ = effective.noise;
  if (node_.kind == core::PropertyGraphNodeKind::noise || core::graph_is_list(node_.kind)) { layoutNoiseRows(effective); return; }
  if (socket_rows_ && core::graph_has_target(node_.kind)) { layoutTargetRows(effective); return; }
  if (socket_rows_) {
    // A compact card (settings In Attributes) keeps every input socket, captioned, and lists
    // its settings in the summary line below the header.
    const bool summarized = compact_ && std::ranges::any_of(rows_, [](const Row& row) { return !node_graph_fx_card_row(row.spec.id); });
    // Rows start just below the header unless a hint or summary line takes the space.
    double y = socket_rows_->hint || summarized ? 64 : 42;
    input_rects_.assign(socket_rows_->inputs.size(), {}); output_rects_.clear();
    // Outputs lead the card on the right, so a long card's output socket stays near its
    // header. Plain input sockets share those rows on the left; control rows start below.
    double outputs_end = y;
    for (const auto& socket : socket_rows_->outputs) {
      (void)socket;
      output_rects_.emplace_back(118, outputs_end, 98, 30); outputs_end += 36;
    }
    const auto below_outputs = [&] { y = std::max(y, outputs_end); };
    // The Fields tab shows only the Field sockets; the Node tab everything else (MAT-012).
    const bool fields = tab() == NodeGraphCardTab::fields;
    const auto& field_ports = socket_rows_->field_ports;
    const auto field_port = [&](std::size_t port) { return std::ranges::find(field_ports, port) != field_ports.end(); };
    for (auto& row : rows_) {
      if (node_graph_fx_card_row(row.spec.id)) continue;
      row.listed = compact_;
      row.visible = !compact_ && (!fields || (row.port && field_port(*row.port)));
      row.rect = {};
      if (row.visible && !row.port) {
        below_outputs();
        const double height = row.spec.id == kNodeGraphDataCell ? DataCellFields::kHeight : 34;
        row.rect = {20, y, 196, height};
        y += height + 6;
      }
    }
    // The Fields tab follows the FX's parameter order; the Node tab its ports.
    std::vector<std::size_t> order;
    if (fields) order = field_ports;
    else for (std::size_t port = 0; port < input_rects_.size(); ++port) order.push_back(port);
    // An FX setting's socket sits left of its row (layoutFxRows), not with the inputs here.
    const auto fx_port = [&](std::size_t port) {
      return std::ranges::any_of(socket_rows_->fx_rows, [&](const NodeGraphFxRow& row) { return row.port == port; });
    };
    for (const auto port : order) {
      // An unnamed socket is an FX node's unused image port ahead of its parameter sockets.
      if (port >= input_rects_.size() || socket_rows_->inputs[port].name.empty() || field_port(port) != fields ||
          fx_port(port))
        continue;
      const bool controls = std::ranges::any_of(rows_, [&](const Row& row) { return row.visible && row.port == port; });
      if (controls) below_outputs();
      const auto top = y;
      for (auto& row : rows_) if (row.visible && row.port == port) { row.rect = {20, y, 196, 34}; y += 40; }
      if (top == y) y += 36;
      // A label beside an output keeps to the left half, clear of the output's label.
      const double width = top < outputs_end ? 98 : 196;
      input_rects_[port] = {20, top, width, y - top - 6};
    }
    below_outputs();
    y = layoutFxRows(y, fields);
    if (input_rects_.empty() && output_rects_.empty()) y += 36;
    if (height_ != y + 6) { prepareGeometryChange(); height_ = y + 6; }
    invalidate(); if (geometryChanged) geometryChanged();
    return;
  }
  // A Primitive, Bend or deformer Modifier card's Field sockets follow its settings (MAT-012).
  field_sockets_ = core::graph_node_field_sockets(node_);
  if (tab() == NodeGraphCardTab::fields) { layoutFieldSockets(); return; }
  const auto visible = core::graph_native_visible_properties(effective);
  const bool native = core::graph_is_native(node_.kind);
  const bool curve_map = node_.kind == core::PropertyGraphNodeKind::curve_map, ordered = native || curve_map;
  const auto geometry = native ? core::graph_native_input_count(node_) : 0;
  // A Field card offers its Field Data input only to Field Types that read it, or while wired.
  const std::size_t hidden = node_.kind == core::PropertyGraphNodeKind::field && geometry > 0 && !core::graph_input(effective, 0) &&
      !core::graph_field_reads_data(core::graph_field_node_kind(effective));
  // Plain geometry sockets start just below the header, the first beside the output.
  output_row_shared_ = geometry > hidden;
  const double first = output_row_shared_ ? 42 : 64;
  double y = first + double(geometry - hidden) * 36;
  auto inputs = std::vector<QRectF>(core::graph_input_count(node_));
  for (std::size_t port = hidden; port < geometry; ++port)
    inputs[port] = {20, first + double(port - hidden) * 36., port == hidden ? 98. : 196., 30};
  bool changed{};
  std::size_t leading{};
  for (std::size_t index = 0; index < rows_.size(); ++index) {
    auto& row = rows_[index];
    if (row.spec.id == "@reference") {
      const QRectF rect(20, y, 196, node_graph_reference_height(effective.reference));
      changed |= !row.visible || row.rect != rect;
      row.visible = true; row.rect = rect; y += rect.height() + 6; ++leading; continue;
    }
    update_node_graph_card_field_spec(effective, row.spec, row.port);
    const auto label = native_property_label(effective, row.spec);
    if (row.spec.label != label) { row.spec.label = label; damage(row.rect); }
    const bool listed = native ? index - leading < visible.size() && visible[index - leading] : curve_map || node_graph_card_field_visible(effective, row.spec, row.port);
    // A compact card keeps a wired setting's socket, captioned, and drops the row.
    const bool shown = listed && !compact_;
    const bool wired = compact_ && listed && ordered && row.port && core::graph_input(effective, *row.port);
    const QRectF rect = !ordered && row.port ? row.rect : QRectF(20, y, 196, 34);
    changed |= row.visible != shown || (shown && row.rect != rect);
    // A compact vector math card summarizes its Mode; its operands keep their sockets.
    row.visible = shown; row.listed = listed && !(core::graph_is_vector_math(node_.kind) && row.port); row.rect = rect;
    if (ordered || !row.port) {
      if (shown || wired) { if (row.port && *row.port < inputs.size()) inputs[*row.port] = rect; y += 40; }
    }
  }
  if (!ordered) for (std::size_t port = 0; port < inputs.size(); ++port) {
    if (!core::graph_input_active(node_.kind, port)) continue;
    inputs[port] = {20, y, 196, 34};
    for (auto& row : rows_) if (row.visible && row.port == port) {
      const auto rect = core::graph_is_vector_math(node_.kind)
          ? node_graph_vector_component_rect(inputs[port], port == 3, row.spec.id.ends_with(".y") ? 1 : 0) : inputs[port];
      changed |= row.rect != rect; row.rect = rect;
    }
    y += 40;
  }
  changed |= inputs != input_rects_; input_rects_ = std::move(inputs);
  if (compact_) {
    // Profiles are edited in Attributes with the other settings.
    changed |= !profile_rect_.isEmpty(); profile_rect_ = {};
  } else if (curve_map || node_.kind == core::PropertyGraphNodeKind::trim_curve || node_.kind == core::PropertyGraphNodeKind::blend_geometry ||
      node_.kind == core::PropertyGraphNodeKind::field) {
    const QRectF rect(20, y, 196, row_painter_.profileHeight(node_.kind));
    changed |= profile_rect_ != rect; profile_rect_ = rect; y += rect.height() + 6;
  }
  if (!compact_ && node_.kind == core::PropertyGraphNodeKind::shader_gradient_ramp) {
    const QRectF rect(20, y, 196, 28);
    changed |= ramp_rect_ != rect; ramp_rect_ = rect; y += rect.height() + 6;
  } else {
    changed |= !ramp_rect_.isEmpty(); ramp_rect_ = {};
  }
  const double height = y + 6;
  if (height_ != height) { prepareGeometryChange(); height_ = height; changed = true; }
  if (changed) { invalidate(); if (geometryChanged) geometryChanged(); }
}
void NodeGraphPaintedCard::effectiveInputs(const core::PropertyGraphNode& effective) { layoutRows(effective); }
void NodeGraphPaintedCard::layoutTargetRows(const core::PropertyGraphNode& effective) {
  double y = 64;
  input_rects_.assign(core::graph_input_count(effective), {}); output_rects_.clear();
  for (auto& field : rows_) {
    if (field.spec.id.starts_with("@")) continue;
    update_node_graph_card_field_spec(effective, field.spec, field.port);
    field.visible = node_graph_card_field_visible(effective, field.spec, field.port);
    if (field.spec.id == "mode" && effective.kind == core::PropertyGraphNodeKind::write_property) field.visible = false;
    // A compact card (settings In Attributes) summarizes its settings and reference, keeping
    // its sockets and Property sockets list.
    field.listed = compact_ && field.visible;
    if (compact_) field.visible = false;
    if (!field.port && field.visible) { field.rect = {20, y, 196, 34}; y += 40; }
  }
  if (effective.kind != core::PropertyGraphNodeKind::write_property) for (std::size_t port = 0; port < input_rects_.size(); ++port) {
    if (!core::graph_input_active(effective.kind, port)) continue;
    input_rects_[port] = {20, y, 196, 34};
    for (auto& field : rows_) if (field.port == port) field.rect = input_rects_[port];
    y += 40;
  }
  for (auto& field : rows_) if (field.spec.id == "@reference" || field.spec.id == "@track") {
    field.visible = !compact_;
    if (compact_) { field.rect = {}; continue; }
    field.rect = {20, y, 196, field.spec.id == "@track" ? 34. : node_graph_reference_height(effective.reference)};
    y = field.rect.bottom() + 6;
  }
  auto& probe = row_painter_.propertyProbe(effective, connected_outputs_, property_view_, cardWidth() - 16, socket_rows_->properties);
  property_view_ = probe.viewState();
  for (auto& field : rows_) if (field.spec.id == "@outputs") field.rect = {8, y, cardWidth() - 16, double(probe.height())};
  for (const auto& socket : socket_rows_->outputs) {
    const auto rect = probe.socketRect(socket.id.text()); output_rects_.push_back(rect ? rect->translated(8, y) : QRectF{});
  }
  if (effective.kind == core::PropertyGraphNodeKind::write_property) for (std::size_t port = 0; port < effective.input_properties.size(); ++port)
    if (const auto rect = probe.socketRect(effective.input_properties[port]); rect && port < input_rects_.size()) input_rects_[port] = rect->translated(8, y);
  const auto height = y + probe.height() + 12;
  if (height_ != height) { prepareGeometryChange(); height_ = height; }
  invalidate(); if (geometryChanged) geometryChanged();
}
void NodeGraphPaintedCard::layoutFieldSockets() {
  bool changed{};
  for (auto& row : rows_) {
    changed |= row.visible;
    row.visible = false;
  }
  double y = 64;
  std::vector<QRectF> inputs(inputPortCount());
  for (const auto& socket : field_sockets_) {
    if (socket.port < inputs.size()) inputs[socket.port] = {20, y, 196, 30};
    y += 36;
  }
  changed |= inputs != input_rects_;
  input_rects_ = std::move(inputs);
  profile_rect_ = {};
  if (height_ != y + 6) {
    prepareGeometryChange();
    height_ = y + 6;
    changed = true;
  }
  if (changed) {
    invalidate();
    if (geometryChanged) geometryChanged();
  }
}
void NodeGraphPaintedCard::setProfileView(NodeGraphProfileView state, core::EditorServices& editor) {
  profile_view_ = std::move(state);
  refreshValues(editor, {}, address_key_);
  damage(profile_rect_);
}
void NodeGraphPaintedCard::refresh(const core::PropertyGraphNode& node, bool selected, double frame, double fps, QString diagnostic) {
  const auto previous_output_type = outputType();
  const bool header = title() != node_graph_card_title(node) || selected_ != selected || diagnostic_ != diagnostic;
  const bool compact = graph_node_card_compact(node.kind) && !node_card_shows_settings(node);
  // A reference's editor is shorter while absolute (no owner-relative path).
  const bool reference_mode = node_.reference.absolute != node.reference.absolute;
  if (reference_mode) layout_kind_.reset();
  const bool values = compact != compact_ || reference_mode || node_.native_values != node.native_values || node_.kind != node.kind || node_.inputs != node.inputs || node_.input_properties != node.input_properties || node_.noise != node.noise;
  if (compact != compact_) {
    // The layout cache keys on the node alone; a mode switch must relayout it.
    compact_ = compact; layout_kind_.reset(); damage({8, 36, 228, 36});
  }
  if (node_.trim_profiles != node.trim_profiles || node_.shape_profile != node.shape_profile) damage(profile_rect_);
  if (node_.gradient_stops != node.gradient_stops) damage(ramp_rect_);
  if (node_.reference != node.reference) {
    if (const auto* reference = row("@reference")) damage(reference->rect);
    if (compact_) damage({8, 36, 228, 36});
  }
  if (node_.input_properties != node.input_properties) layout_kind_.reset();
  node_ = node; selected_ = selected; diagnostic_ = std::move(diagnostic);
  if (previous_output_type != outputType()) damage({216, 40, 20, 30});
  frame_ = frame; fps_ = fps;
  const auto text = node_graph_card_output_text(node_, inspection_, frame_, fps_);
  if (text != inspection_text_) { inspection_text_ = text; damage({8, 36, 228, 36}); }
  setToolTip(diagnostic_);
  if (values) layoutRows(node);
  if (header) invalidate();
}
void NodeGraphPaintedCard::refreshValues(core::EditorServices& editor,
    const NodeGraphNativeRow::Addresses& addresses, const QString& address_key, NodeGraphCardSamples samples) {
  MotionPathUiStageScope stage("node_cards.values");
  const bool rebind = address_key_ != address_key;
  const bool bindings_changed = rebind || binding_revision_ != editor.session.document().mutation_revision();
  binding_revision_ = editor.session.document().mutation_revision();
  address_key_ = address_key;
  const auto unit_context = authored_field_unit_context(editor);
  if (core::graph_node_has_target(node_)) {
    const auto track = core::graph_track_of(node_);
    const auto name = track ? track_reference_text(editor.session.displayed_document(), *track) : QString::fromStdString(std::string(editor.session.displayed_document().name_of(node_.reference.target)));
    if (reference_name_ != name) {
      reference_name_ = name;
      if (const auto* reference = row(core::graph_samples_track(node_.kind) ? "@track" : "@reference")) damage(reference->rect);
      if (compact_) damage({8, 36, 228, 36});
    }
  }
  for (auto& row : rows_) {
    ++observations.row_samples;
    if (row.spec.id == "@reference" || row.spec.id == "@track" || row.spec.id == "@outputs") continue;
    if ((node_.kind == core::PropertyGraphNodeKind::noise || core::graph_is_list(node_.kind)) && row.spec.id.starts_with('@')) {
      row.enabled = row.spec.id == kNodeGraphNoiseRemap; continue;
    }
    if (node_graph_fx_card_row(row.spec.id) && row.spec.id.starts_with('@')) { row.enabled = true; continue; }
    if (row.spec.id == kNodeGraphDataCell) {
      // The Source, Column and Key Column names; the compact summary lists them joined.
      row.enabled = true;
      const auto texts = data_cell_texts(editor.session.displayed_document(), editor.data_sources.store(), node_.data_cell);
      if (texts != data_texts_) {
        data_texts_ = texts;
        row.value = core::AnimationValue{data_texts_[0].toStdString() + " · " + data_texts_[1].toStdString()};
        damage(row.rect);
      }
      continue;
    }
    // FX source rows read their object from the socket rows (node_graph_fx_source_row).
    if (socket_rows_ && node_graph_fx_source_of(socket_rows_->fx_rows, row.spec.id)) { row.enabled = true; continue; }
    if (node_graph_structure_row(row.spec.id)) {
      const auto value = node_graph_structure_value(node_, row.spec.id);
      if (value && row.value != *value) { row.value = *value; damage(row.rect); }
      row.enabled = true; continue;
    }
    if (rebind) {
      row.addresses = addresses(row.spec.id == "direction" ? "mode" : row.spec.id); ++observations.row_rebinds;
      row.sample_slots.clear();
      if (samples.graph) for (const auto& address : row.addresses) {
        if (address.owner != samples.owner) break;
        for (std::size_t i = 0; i < samples.graph->nodes.size(); ++i) {
          const auto& node = samples.graph->nodes[i];
          if (address.property != core::graph_parameter_property(samples.graph->id, node.id, row.spec.id)) continue;
          const auto index = core::graph_native_property_index(node, row.spec.id);
          if (index < node.native_values.size()) row.sample_slots.emplace_back(i, index);
          break;
        }
      }
      if (row.sample_slots.size() != row.addresses.size()) row.sample_slots.clear();
    }
    auto units = authored_field_units(unit_context, row.addresses.empty() ? row.spec.id : row.addresses.front().property);
    units.suffix = node_graph_fx_suffix(row.spec.id);
    if (row.units != units) { row.units = units; damage(row.rect); }
    if (bindings_changed) {
      bool node_fx{};
      for (const auto& address : row.addresses)
        node_fx |= !core::graphs_writing_property(editor.session.document(), address.owner, address.property).empty();
      if (row.node_fx != node_fx) { row.node_fx = node_fx; damage(row.rect); }
    }
    std::optional<core::AnimationValue> value; bool mixed{};
    const auto accept = [&](core::AnimationValue sample) {
      if (row.spec.id == "direction" && std::get<std::string>(sample) != "write_property") sample = std::string{"read_animated"};
      sample = node_graph_fx_display(row.spec.id, node_graph_noise_display(row.spec.id, std::move(sample)));
      mixed |= value && *value != sample; if (!value) value = sample;
    };
    // The structural address key includes node ordering, canonical settings sources and
    // schema. Read today's sampled slots, including disabled-track and graph overrides.
    const bool direct = samples.graph && row.sample_slots.size() == row.addresses.size() &&
        std::ranges::all_of(row.sample_slots, [&](auto slot) {
          return slot.first < samples.graph->nodes.size() && slot.second < samples.graph->nodes[slot.first].native_values.size();
        });
    if (direct) {
      for (const auto& [node, index] : row.sample_slots) { accept(samples.graph->nodes[node].native_values[index]); ++observations.direct_samples; }
    } else for (const auto& address : row.addresses)
      if (const auto sample = core::animation_base_value(editor.session.displayed_document(), address.owner, address.property)) accept(*sample);
    bool known_editable{};
    if (direct && !row.addresses.empty() && samples.owner_editable) {
      // Validated native parameter slots share their canonical owner's lock scopes.
      // Recheck each refresh, never retain this result across document or frame edits.
      if (!samples.owner_editable->has_value())
        *samples.owner_editable = core::animation_component_editable(editor.session.document(), row.addresses.front());
      known_editable = **samples.owner_editable;
    }
    const auto feedback = authored_field_presentation(editor, row.addresses, known_editable);
    const bool enabled = !row.addresses.empty() && feedback.editable;
    bool driven{};
    for (const auto& address : row.addresses) for (const auto& write : editor.node_graphs.graph_evaluation().writes)
      driven |= write.owner == address.owner && core::graph_properties_overlap(editor.session.document(), address.owner, address.property, write.property);
    if (row.value != value || row.mixed != mixed || row.enabled != enabled || row.animation != feedback.state || row.graph_driven != driven) {
      ++observations.row_changes;
      row.value = value; row.mixed = mixed; row.enabled = enabled; row.animation = feedback.state; row.graph_driven = driven;
      if (row.visible) damage(row.rect.adjusted(-2, -2, 2, 2));
      else if (compact_ && row.listed) damage({8, 36, 228, 36});
    }
    if (node_graph_field_reference(node_.kind, row.spec.id)) {
      const auto* text = value && !mixed ? std::get_if<std::string>(&*value) : nullptr;
      const auto name = text && !text->empty() ? QString::fromStdString(std::string(editor.session.displayed_document().name_of(core::Uuid{*text}))) : QString{};
      if (row.reference_name != name) { row.reference_name = name; if (row.visible) damage(row.rect.adjusted(-2, -2, 2, 2)); }
    }
  }
  if (!profile_rect_.isEmpty()) {
    const auto& spec = node_graph_profile_spec(node_.kind); const auto count = spec.names.size();
    profiles_.resize(count); profile_animation_.resize(count); profile_addresses_.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
      const auto& name = spec.names[i];
      if (rebind) profile_addresses_[i] = node_graph_profile_targets(addresses("profile." + std::string(name)));
      const auto selected = i < profile_view_.selected.size() ? std::span<const core::Uuid>(profile_view_.selected[i]) : std::span<const core::Uuid>{};
      auto next = node_graph_profile_presentation(editor, profile_addresses_[i], selected);
      const auto animation = authored_field_presentation(editor, next.keys).state;
      if (profiles_[i] != next || profile_animation_[i] != animation) {
        profiles_[i] = std::move(next); profile_animation_[i] = animation; damage(profile_rect_);
      }
    }
  }
}
void NodeGraphPaintedCard::damage(QRectF rect) { dirty_ += rect.toAlignedRect(); update(rect); }
void NodeGraphPaintedCard::invalidate() {
  if (!profile_rect_.isEmpty()) {
    const auto height = row_painter_.profileHeight(node_.kind);
    if (height != profile_rect_.height()) {
      prepareGeometryChange(); height_ += height - profile_rect_.height(); profile_rect_.setHeight(height);
      if (geometryChanged) geometryChanged();
    }
  }
  damage(boundingRect());
}
NodeGraphPaintedCard::~NodeGraphPaintedCard() { cache_->erase(this); }
void NodeGraphPaintedCard::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget*) {
  MotionPathUiStageScope stage("node_cards.paint_setup"); ++observations.paints;
  const auto theme_key = QString::number(theme_.palette().cacheKey()) + theme_.font().key() +
      QString::number(static_cast<int>(effective_ui_theme(&theme_))) + theme_.styleSheet();
  if (theme_key_ != theme_key) { theme_key_ = theme_key; dirty_ += boundingRect().toAlignedRect(); }
  const double scale = std::hypot(painter->worldTransform().m11(), painter->worldTransform().m12()) * painter->device()->devicePixelRatioF();
  const QSize pixels = (boundingRect().size() * scale).toSize();
  if (auto* image_cache = cache_->acquire(this, pixels, [this] { dirty_ += boundingRect().toAlignedRect(); })) {
    if (cache_scale_ != scale) {
      cache_scale_ = scale; dirty_ += boundingRect().toAlignedRect();
    }
    if (!dirty_.isEmpty()) {
      ++observations.cache_updates;
      if (QRegion(boundingRect().toAlignedRect()).subtracted(dirty_).isEmpty()) ++observations.full_redraws;
      stage.next("node_cards.cache_redraw");
      image_cache->setDevicePixelRatio(scale);
      QPainter image(image_cache); image.setClipRegion(dirty_);
      image.setCompositionMode(QPainter::CompositionMode_Source); image.fillRect(boundingRect(), Qt::transparent);
      image.setCompositionMode(QPainter::CompositionMode_SourceOver); draw(image, dirty_.boundingRect()); dirty_ = {};
    } else ++observations.cache_hits;
    stage.next("node_cards.cache_blit");
    painter->drawImage(boundingRect(), *image_cache);
  } else { draw(*painter, option->exposedRect); }
}
void NodeGraphPaintedCard::setEditorProperty(std::string_view property) {
  if (editor_property_ == property) return;
  const auto invalidate_row = [this](std::string_view id) {
    if (id == "@profiles") damage(profile_rect_);
    else if (const auto* value = row(id)) damage(value->rect);
  };
  invalidate_row(editor_property_); editor_property_ = property; invalidate_row(editor_property_);
}
void NodeGraphPaintedCard::draw(QPainter& p, QRectF exposed) {
  MotionPathUiStageScope stage("node_cards.chrome");
  p.setRenderHint(QPainter::Antialiasing); p.setFont(theme_.font());
  const QRectF body(8, 8, cardWidth() - 16, height_);
  paint_node_graph_card(p, body, node_.kind, title(), selected_, !diagnostic_.isEmpty(), theme_, exposed, hasFieldsTab() ? 2 : 0);
  if (hasFieldsTab() && QRectF(body.left(), body.top(), body.width(), 27).intersects(exposed))
    paint_node_graph_card_tabs(p, body, tab(), theme_);
  // A card whose first input shares the output's row keeps its readout on the right half.
  const QRectF hint_rect = output_row_shared_ ? QRectF(118, 42, 98, 30) : QRectF(20, 36, 196, 24);
  if (hint_rect.intersects(exposed)) {
    p.setPen(neutral_theme_color(QColor("#92979F"), &theme_));
    const auto hint = socket_rows_ && socket_rows_->hint ? *socket_rows_->hint :
        node_.kind == core::PropertyGraphNodeKind::group_input ? QString("Drop input wires to add sockets") :
        node_.kind == core::PropertyGraphNodeKind::group_output ? QString("Drop output wires to add sockets") :
        compact_ && !summary().isEmpty() ? summary() :
        socket_rows_ && node_.kind != core::PropertyGraphNodeKind::set_point_position ? QString{} : inspection_text_;
    p.drawText(hint_rect, Qt::AlignRight | Qt::AlignVCenter,
               p.fontMetrics().elidedText(hint, Qt::ElideRight, int(hint_rect.width())));
  }
  for (std::size_t port = 0; port < input_rects_.size(); ++port) {
    if (node_.kind == core::PropertyGraphNodeKind::write_property) continue;
    if (!core::graph_is_vector_math(node_.kind) && std::ranges::any_of(rows_, [&](const auto& row) { return row.visible && row.port == port; })) continue;
    const auto& label = input_rects_[port];
    // A driven FX setting in a folded section wires to the section header, which keeps its title.
    if (std::ranges::any_of(rows_, [&](const Row& row) {
          return row.visible && row.rect == label && row.spec.id.starts_with(kNodeGraphFxSectionPrefix);
        }))
      continue;
    if (!label.intersects(exposed)) continue;
    if (core::graph_is_vector_math(node_.kind)) {
      row_painter_.paintLabel(p, QRectF(label.topLeft(), QSizeF(kGraphVectorLabelWidth, label.height())), QString::fromUtf8(core::graph_input_label(node_.kind, port).data()));
      continue;
    }
    p.setPen(neutral_theme_color(QColor("#B9BCC2"), &theme_));
    // A compact Noise or list card captions a wired setting's socket with the setting's name.
    if (compact_ && (node_.kind == core::PropertyGraphNodeKind::noise || core::graph_is_list(node_.kind))) {
      const auto hidden = std::ranges::find(rows_, std::optional{port}, &Row::port);
      if (hidden != rows_.end()) {
        p.drawText(label, Qt::AlignVCenter, QString::fromStdString(hidden->spec.label));
        continue;
      }
    }
    if (const auto* socket = fieldSocket(port)) {
      p.drawText(label, Qt::AlignVCenter, QString::fromStdString(socket->label));
      continue;
    }
    p.drawText(label, Qt::AlignVCenter, socket_rows_ && !core::graph_has_target(node_.kind) ? QString::fromStdString(socket_rows_->inputs[port].name) :
        core::graph_is_native(node_.kind) ? native_input_label(node_, port) : QString::fromUtf8(core::graph_input_label(node_.kind, port).data()));
  }
  if (socket_rows_ && !core::graph_has_target(node_.kind)) {
    p.setPen(neutral_theme_color(QColor("#B9BCC2"), &theme_));
    for (std::size_t i = 0; i < output_rects_.size(); ++i) if (output_rects_[i].intersects(exposed))
      p.drawText(output_rects_[i], Qt::AlignRight | Qt::AlignVCenter, QString::fromStdString(socket_rows_->outputs[i].name));
    if (input_rects_.empty() && output_rects_.empty()) p.drawText(QRectF(20, 64, 196, 30), Qt::AlignVCenter, "No interface sockets");
  }
  stage.next("node_cards.rows");
  for (const auto& row : rows_) if (row.visible && row.spec.id != editor_property_ && row.rect.intersects(exposed)) { ++observations.row_paints; drawRow(p, row); }
  stage.next("node_cards.profiles");
  if (editor_property_ != "@profiles" && profile_rect_.intersects(exposed)) drawProfile(p);
  if (editor_property_ != "@ramp" && ramp_rect_.intersects(exposed)) drawRamp(p);
  stage.next("node_cards.sockets");
  const auto ringed = spring_fields_ ? fieldPorts() : std::vector<std::size_t>{};
  for (std::size_t port = 0; port < inputPortCount(); ++port)
    if (const auto pos = inputPosition(port)) {
      const auto local = mapFromScene(*pos);
      if (QRectF(local - QPointF(6, 6), QSizeF(12, 12)).intersects(exposed))
        // A Mask input connects like any Image input but is drawn in the mask colour.
        paint_node_graph_socket(p, local, socket_rows_ && socket_rows_->mask_input == port ? QStringLiteral("Mask")
                                                                                         : inputSocketType(port), theme_);
      // A Field dragged over the card: its Field sockets are ringed to show where it can go.
      if (std::ranges::find(ringed, port) != ringed.end()) {
        p.setPen(QPen(theme_color(QColor("#E9A76A"), &theme_), 2)); p.setBrush(Qt::NoBrush);
        p.drawEllipse(local, 9, 9);
      }
    }
  for (const auto& socket : outputSockets()) if (const auto point = outputPosition(socket)) {
    const auto local = mapFromScene(*point);
    if (QRectF(local - QPointF(6, 6), QSizeF(12, 12)).intersects(exposed)) paint_node_graph_socket(p, local, outputType(socket), theme_);
  }
}
// The ramp's stops as a bar (authored colors, never themed) over a checkerboard for alpha.
void NodeGraphPaintedCard::drawRamp(QPainter& p) {
  if (ramp_rect_.isEmpty()) return;
  const auto bar = ramp_rect_.adjusted(0, 4, 0, -4);
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.fillRect(bar, theme_color(QColor("#5A5A5A"), &theme_));
  auto stops = node_.gradient_stops;
  std::ranges::stable_sort(stops, {}, &core::GradientStop::offset);
  QLinearGradient gradient(bar.topLeft(), bar.topRight());
  for (const auto& stop : core::linearized_gradient_stops(stops, 12, core::BlendColorSpace::linear_srgb)) {
    const auto shown = core::color_in_space(stop.color, core::ColorSpace::srgb);
    gradient.setColorAt(std::clamp(stop.offset, 0.0, 1.0), QColor::fromRgbF(float(std::clamp(shown.red, 0.0, 1.0)),
        float(std::clamp(shown.green, 0.0, 1.0)), float(std::clamp(shown.blue, 0.0, 1.0)), float(std::clamp(shown.alpha, 0.0, 1.0))));
  }
  p.setBrush(gradient);
  p.setPen(QPen(theme_color(QColor("#202020"), &theme_), 1));
  p.drawRoundedRect(bar, 3, 3);
  p.restore();
}
void NodeGraphPaintedCard::drawProfile(QPainter& p) {
  if (profile_rect_.isEmpty()) return;
  p.save(); p.translate(profile_rect_.topLeft());
  const auto& spec = node_graph_profile_spec(node_.kind);
  const bool blend = spec.names.size() == 1;
  // A Field card offers only the curves its Field Type reads.
  const auto tab = node_graph_profile_tab(node_, profile_view_.tab);
  const auto area = row_painter_.paintProfileChrome(p, QRect(QPoint{}, profile_rect_.size().toSize()), node_.kind, tab,
                                                    node_graph_profiles_used(node_));
  const auto graph = area.adjusted(12, 12, -12, -12);
  p.fillRect(area, theme_color(QColor("#262725"), &theme_)); paint_profile_grid(p, graph, theme_);
  const auto* state = tab < static_cast<int>(profiles_.size()) ? &profiles_[tab] : nullptr;
  const auto& points = state && state->exists ? state->points : blend ? node_.shape_profile :
      node_.kind == core::PropertyGraphNodeKind::field ? node_.field_profiles[tab] : node_.trim_profiles[tab];
  const auto& name = spec.names[tab];
  const auto minimum = core::node_profile_minimum(name), maximum = core::node_profile_maximum(name);
  const ProfileMap map = [=](double x, double y) { return QPointF(graph.left() + x * graph.width(),
      graph.bottom() - (y - minimum) / (maximum - minimum) * graph.height()); };
  const auto accent = theme_color(QColor("#D48643"), &theme_);
  if (state && !state->enabled) p.setOpacity(.5);
  if (state && (state->mixed || state->topology)) {
    p.setPen(theme_color(QColor("#D0D0D0"), &theme_)); p.drawText(graph, Qt::AlignCenter, QString::fromUtf8("—"));
    paint_authored_field(p, area.toRect(), theme_, profile_animation_[tab]); p.restore(); return;
  }
  p.save(); p.setClipRect(graph.adjusted(-2, -2, 2, 2), Qt::IntersectClip); p.setPen(QPen(accent, 2));
  p.drawPath(spline_profile_path(points, map)); p.restore();
  const auto selection = effective_profile_selection(points, tab < static_cast<int>(profile_view_.selected.size())
      ? profile_view_.selected[tab] : std::vector<core::Uuid>{});
  if (!selection.empty()) {
    const auto selected = std::ranges::find(points, selection.front(), &core::SplineProfilePoint::id);
    paint_profile_tangents(p, points, map, static_cast<std::size_t>(selected - points.begin()));
  }
  paint_profile_points(p, points, map, accent, theme_, [&](const auto& id) {
    return std::ranges::find(selection, id) != selection.end();
  });
  if (tab < static_cast<int>(profile_animation_.size())) paint_authored_field(p, area.toRect(), theme_, profile_animation_[tab]);
  p.restore();
}
void NodeGraphPaintedCard::drawNoiseRow(QPainter& p, const Row& row) {
  const auto text = neutral_theme_color(QColor("#B9BCC2"), &theme_);
  const auto accent = theme_color(QColor("#D48643"), &theme_);
  const auto label = QString::fromStdString(row.spec.label);
  p.save(); p.setRenderHint(QPainter::Antialiasing);
  if (row.spec.id == kNodeGraphListAdd) {
    p.setPen(QPen(text, 1.5));
    const QPointF c(row.rect.left() + 6, row.rect.center().y());
    p.drawLine(c - QPointF(4, 0), c + QPointF(4, 0)); p.drawLine(c - QPointF(0, 4), c + QPointF(0, 4));
    p.restore(); row_painter_.paintLabel(p, row.rect.adjusted(16, 0, 0, 0), label); return;
  }
  if (row.spec.id.starts_with(kNodeGraphNoiseGroupPrefix)) {
    const bool open = node_graph_noise_group_expanded(property_view_, std::string_view(row.spec.id).substr(kNodeGraphNoiseGroupPrefix.size()));
    const QPointF c(row.rect.left() + 6, row.rect.center().y());
    p.setPen(Qt::NoPen); p.setBrush(text);
    p.drawPolygon(open ? QPolygonF{{c.x() - 4, c.y() - 2}, {c.x() + 4, c.y() - 2}, {c.x(), c.y() + 3}}
                       : QPolygonF{{c.x() - 2, c.y() - 4}, {c.x() - 2, c.y() + 4}, {c.x() + 3, c.y()}});
    auto line = text; line.setAlphaF(.25); p.setPen(QPen(line, 1));
    p.drawLine(QPointF(row.rect.left(), row.rect.bottom() - .5), QPointF(row.rect.right(), row.rect.bottom() - .5));
    p.restore(); row_painter_.paintLabel(p, row.rect.adjusted(16, 0, 0, 0), label); return;
  }
  if (row.spec.id.starts_with(kNodeGraphNoiseLinkedPrefix)) {
    const bool wired = row.port && core::graph_input(node_, *row.port);
    const auto* fallback = std::get_if<std::string>(&row.spec.initial);
    // A row with a default names it while unwired (a Material Noise's Position reads World).
    const QString state = wired ? QStringLiteral("Linked")
        : fallback && !fallback->empty() ? QString::fromStdString(*fallback)
        : core::graph_is_list(node_.kind) ? QStringLiteral("None") : QStringLiteral("Linked");
    p.setPen(accent); p.drawText(row.rect, Qt::AlignRight | Qt::AlignVCenter, state);
    p.restore(); row_painter_.paintLabel(p, row.rect.adjusted(0, 0, -56, 0), label); return;
  }
  const auto area = row.rect;
  p.fillRect(area, theme_color(QColor("#262725"), &theme_));
  const auto graph = area.adjusted(10, 10, -10, -10);
  paint_profile_grid(p, graph, theme_);
  const ProfileMap map = [=](double x, double y) { return QPointF(graph.left() + x * graph.width(), graph.bottom() - y * graph.height()); };
  p.setClipRect(graph.adjusted(-2, -2, 2, 2), Qt::IntersectClip); p.setPen(QPen(accent, 2)); p.setBrush(Qt::NoBrush);
  const auto& points = node_.noise.remap;
  if (points.empty()) p.drawLine(map(0, 0), map(1, 1)); else p.drawPath(spline_profile_path(points, map));
  p.setClipping(false);
  if (!points.empty()) paint_profile_points(p, points, map, accent, theme_);
  p.restore();
}
std::vector<NodeGraphPaintedCard::DrivableSetting> NodeGraphPaintedCard::drivableSettings() const {
  std::vector<DrivableSetting> settings;
  if (!compact_) return settings;
  for (const auto& row : rows_) {
    if (!row.port || row.visible || row.spec.id.starts_with('@') || core::graph_input(node_, *row.port)) continue;
    if (*row.port < input_rects_.size() && !input_rects_[*row.port].isEmpty()) continue;
    if (std::ranges::any_of(settings, [&](const auto& setting) { return setting.port == *row.port; })) continue;
    settings.push_back({*row.port, QString::fromStdString(row.spec.label), native_field_tooltip(row.spec)});
  }
  return settings;
}
QString NodeGraphPaintedCard::summary() const {
  // The first two settings a compact card no longer shows as rows, wired ones aside. A reference
  // or query card names the object or track it reads first.
  QStringList parts;
  if (core::graph_node_has_target(node_)) {
    const bool named = core::graph_samples_track(node_.kind) || node_.reference.absolute;
    const auto target = named ? reference_name_ : QString::fromStdString(core::graph_reference_path(node_.reference));
    if (!target.isEmpty()) parts.push_back(target);
  }
  for (const auto& row : rows_) {
    if (parts.size() == 2) break;
    if (!row.listed || row.visible || row.spec.id.starts_with('@') || (row.port && core::graph_input(node_, *row.port))) continue;
    const auto value = row.value.value_or(row.spec.initial);
    QString text;
    if (const auto* number = std::get_if<double>(&value)) {
      text = QLocale::c().toString(*number, 'f', 2);
      while (text.contains('.') && (text.endsWith('0') || text.endsWith('.'))) text.chop(1);
    } else if (const auto* integer = std::get_if<std::int64_t>(&value)) {
      const auto labels = native_choice_labels(row.spec);
      text = !row.spec.choices.empty() && *integer >= 0 && *integer < labels.size() ? labels[int(*integer)] : QString::number(*integer);
    } else if (const auto* flag = std::get_if<bool>(&value)) {
      text = *flag ? QStringLiteral("On") : QStringLiteral("Off");
    } else if (const auto* string = std::get_if<std::string>(&value)) {
      text = QString::fromStdString(*string);
      if (!row.spec.choices.empty()) {
        const auto ids = QString::fromStdString(row.spec.choices).split('|');
        const auto labels = native_choice_labels(row.spec);
        if (const auto at = ids.indexOf(text); at >= 0 && at < labels.size()) text = labels[at];
      }
    } else if (const auto* color = std::get_if<core::Color>(&value)) {
      text = qt_color(*color).name().toUpper();
    }
    if (row.mixed) text = QStringLiteral("—");
    if (!text.isEmpty()) parts.push_back(QString::fromStdString(row.spec.label) + ' ' + text);
  }
  return parts.join(QStringLiteral(" · "));
}

void NodeGraphPaintedCard::drawDataCellRow(QPainter& p, const Row& row) {
  // Three dropdown faces (Source, Column, Key Column); a click opens DataCellFields over them.
  static const std::array<const char*, 3> labels{"Source", "Column", "Key Column"};
  for (std::size_t index = 0; index < labels.size(); ++index) {
    core::NativeGraphProperty spec;
    spec.id = "@data." + std::to_string(index);
    spec.label = labels[index];
    spec.choices = "value";
    spec.choice_labels = data_texts_[index].isEmpty() ? std::string("None")
                                                      : data_texts_[index].toStdString();
    std::ranges::replace(spec.choice_labels, '|', '/');
    p.save();
    p.translate(row.rect.topLeft() + QPointF(0, double(index) * 36));
    row_painter_.paint(p, QRect(0, 0, int(row.rect.width()), 30), spec, core::AnimationValue{std::string("value")},
                       row.enabled, false, false, {});
    p.restore();
  }
}

void NodeGraphPaintedCard::drawRow(QPainter& p, const Row& row) {
  if ((node_.kind == core::PropertyGraphNodeKind::noise || core::graph_is_list(node_.kind)) && row.spec.id.starts_with('@')) { drawNoiseRow(p, row); return; }
  if (row.spec.id.starts_with(kNodeGraphFxSectionPrefix)) { drawNoiseRow(p, row); return; }
  if (row.spec.id == "@reference") { row_painter_.paintReference(p, row.rect.toRect(), node_.reference, reference_name_); return; }
  if (const auto* source = socket_rows_ ? node_graph_fx_source_of(socket_rows_->fx_rows, row.spec.id) : nullptr) {
    row_painter_.paintFxSource(p, row.rect.toRect(), *source); return;
  }
  if (row.spec.id == "@track") { row_painter_.paintTrack(p, row.rect.toRect(), core::graph_track_of(node_), reference_name_); return; }
  if (row.spec.id == kNodeGraphDataCell) { drawDataCellRow(p, row); return; }
  if (row.spec.id == "@outputs") {
    auto& probe = row_painter_.propertyProbe(node_, connected_outputs_, property_view_, int(row.rect.width()), socket_rows_->properties);
    p.save(); p.translate(row.rect.topLeft()); probe.paintControl(p); p.restore(); return;
  }
  p.save(); p.translate(row.rect.topLeft());
  const QRect rect(QPoint{}, row.rect.size().toSize());
  const auto value = row.value.value_or(row.spec.initial);
  QRect field_rect;
  if (node_graph_field_reference(node_.kind, row.spec.id)) {
    const auto* text = std::get_if<std::string>(&value);
    field_rect = row_painter_.paintObjectReference(p, rect, QString::fromStdString(row.spec.label),
        text && !text->empty() ? std::optional{core::Uuid{*text}} : std::nullopt, row.reference_name, row.enabled, row.mixed);
  } else field_rect = row_painter_.paint(p, rect, row.spec, value, row.enabled, row.mixed, row.node_fx, row.units);
  paint_authored_field(p, field_rect, theme_, row.animation, std::holds_alternative<core::Color>(value), row.graph_driven);
  p.restore();
}
}
