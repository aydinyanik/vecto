#include "vecto/core/graph_shader.hpp"
#include "node_graph_node.hpp"
#include "attribute_tooltips.hpp"
#include "node_graph_reference_controls.hpp"
#include "node_graph_card_paint.hpp"
#include <QtGui/QPixmap>
#include "node_graph_card_schema.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

NodeGraphNode::NodeGraphNode(const core::PropertyGraphNode& node)
  : node_(node) {
  setObjectName("nodeGraphNode"); setAccessibleName(QString::fromUtf8(core::graph_family_label(node.kind).data()));
  setProperty("attributeDividerInset", static_cast<int>(margin + 1));
  setAttribute(Qt::WA_TranslucentBackground);
  setStyleSheet(attribute_divider_theme() + "QWidget#nodeGraphNode{background:transparent;}");
  if (core::graph_has_modes(node.kind)) {
    modeField = new QComboBox(this); modeField->setObjectName("nodeGraphMode");
    modeField->setAccessibleName(accessibleName() + " · Mode"); modeField->setPlaceholderText("—");
    for (const auto& type : core::kGraphNodeTypes) if (core::graph_node_family(type.kind) == core::graph_node_family(node.kind) && type.kind != core::PropertyGraphNodeKind::write_property)
      modeField->addItem(QString::fromUtf8(core::graph_mode_label(type.kind).data()), QString::fromUtf8(type.id.data()));
    modeField->setGeometry(20, 72, 196, 34);
    if (core::graph_has_reference(node.kind)) {
      modeField->move(20, 112); modeField->setAccessibleName("Read sampling");
      directionField = new QComboBox(this); directionField->setObjectName("nodeGraphReadWrite");
      directionField->setAccessibleName("Object Properties · Read / Write"); directionField->addItems({"Read", "Write"});
      directionField->setGeometry(20, 72, 196, 34); bind_combo_default(directionField, 0);
      reference_controls_.push_back(directionField);
    }
    bind_combo_default(modeField, modeField->findData(QString::fromUtf8(core::graph_node_type(core::graph_node_family(node.kind))->id.data())));
    reference_controls_.push_back(modeField);
  }
  const auto create = [&](std::size_t port, const QString& label, double value, QRect geometry) {
    auto* row = ui::make_numeric_field(label, value, {
        .object_name=node.kind == core::PropertyGraphNodeKind::number ? QString("nodeGraphNumber") : QString("nodeGraphInput%1").arg(QChar('A' + static_cast<int>(port))),
        .accessible_name=accessibleName() + " · " + label, .minimum=-100000, .maximum=100000, .decimals=3, .step=1,
        .keyboard_tracking=false}, this); fields_[port] = row;
    row->setGeometry(geometry.translated(margin, margin));
    auto* field = row->editor();
    field->setCompactLayout(true);
  };
  if (node.kind == core::PropertyGraphNodeKind::number || node.kind == core::PropertyGraphNodeKind::integer) {
    create(0, "Value", 0, {12, 64, 196, 34});
    if (node.kind == core::PropertyGraphNodeKind::integer) { fields_[0]->editor()->setRange(-2147483648., 2147483647.); fields_[0]->editor()->setDecimals(0); }
  }
  // Curve Map uses retained native rows plus its curve (bound by the panel).
  if (core::graph_has_input_values(node.kind) && node.kind != core::PropertyGraphNodeKind::curve_map)
    for (std::size_t port = 0; port < core::graph_storage_input_count(node.kind); ++port)
    if (core::graph_number_parameter(node.kind, port) && !core::graph_is_vector_math(node.kind)) {
      const auto label = port < core::graph_node_type(node.kind)->input_count ? core::graph_input_label(node.kind, port) : std::string_view{};
      create(port, QString::fromUtf8(label.data(), label.size()), core::graph_input_defaults(node.kind)[port], {12, 68 + inputOffset(node.kind) + static_cast<int>(40 * port), 196, 34});
      if (core::graph_is_raycast(node.kind) && port >= 3) fields_[port]->editor()->setMinimum(0);
      if (node.kind == core::PropertyGraphNodeKind::sample_field && port >= 2) {
        fields_[port]->editor()->setMinimum(port == 3 ? 1 : 0);
        fields_[port]->editor()->setDecimals(0);
      }
      if (node.kind == core::PropertyGraphNodeKind::color && port == 3) fields_[port]->editor()->setRange(0, 1);
      if (node.kind == core::PropertyGraphNodeKind::noise && (port == 2 || port == 3)) fields_[port]->editor()->setMinimum(.001);
      if (node.kind == core::PropertyGraphNodeKind::substring) { fields_[port]->editor()->setRange(0, core::kGraphStringLimit); fields_[port]->editor()->setDecimals(0); }
    }
  for (std::size_t port = 0; port < strings.size(); ++port) if (core::graph_string_parameter(node.kind, port)) {
    auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
    const auto label = node.kind == core::PropertyGraphNodeKind::string ? std::string_view{"Value"} : core::graph_input_label(node.kind, port);
    auto* field = strings[port] = new QLineEdit(row); field->setObjectName(QString("nodeGraphString%1").arg(port));
    field->setAccessibleName(accessibleName() + " · " + QString::fromUtf8(label.data(), label.size()));
    field->setMaxLength(core::kGraphStringLimit); field->installEventFilter(this);
    auto* caption = new QLabel(QString::fromUtf8(label.data(), label.size()), row); caption->setBuddy(field);
    layout->addWidget(caption); layout->addWidget(field, 1);
    row->setGeometry(20, 76 + modeOffset(node.kind) + 40 * port, 196, 34); reference_controls_.push_back(row);
    field->setToolTip(QString::fromUtf8(node_graph_string_help(node.kind, port).data()));
  }
  for (std::size_t port = 0; port < booleans.size(); ++port)
    if ((node.kind == core::PropertyGraphNodeKind::boolean && port == 0) || core::graph_boolean_parameter(node.kind, port)) {
      auto* field = booleans[port] = new MixedStateCheckBox(node.kind == core::PropertyGraphNodeKind::boolean ? "Value" : QString::fromUtf8(core::graph_input_label(node.kind, port).data()), this);
      field->setObjectName(QString("nodeGraphBoolean%1").arg(port)); field->setAccessibleName(accessibleName() + " · " + field->text());
      field->setGeometry(20, 76 + modeOffset(node.kind) + 40 * port, 196, 34); reference_controls_.push_back(field);
    }
  if (node.kind == core::PropertyGraphNodeKind::geometry_output) {
    enumField = new QComboBox(this); enumField->setObjectName("nodeGraphEnum"); enumField->setAccessibleName("Geometry Output Value");
    enumField->addItem("Curves", "curves"); enumField->addItem("Points Only", "points-only");
    enumField->setGeometry(20, 72, 196, 34); bind_combo_default(enumField, 0); reference_controls_.push_back(enumField);
  }
  if (core::graph_has_target(node.kind)) createReferenceControls();
  if (core::graph_has_target(node.kind)) {
    property_controls_ = new NodeGraphPropertyControls(this);
    auto* body = new QVBoxLayout(this); body->setContentsMargins(20, outputsTop(node.kind), 20, 20);
    body->setSizeConstraint(QLayout::SetFixedSize); property_controls_->setMinimumWidth(296); body->addWidget(property_controls_);
    property_controls_->geometryChanged = [this] { layout()->activate(); update(); if (geometryChanged) geometryChanged(); };
  } else setFixedSize(cardWidth + 2 * margin, bodyHeight(node.kind) + 2 * margin);
}

const core::PropertyGraphNode& NodeGraphNode::node() const { return node_; }

void NodeGraphNode::setNoiseControls(QWidget* controls) {
  noise_controls_ = controls;
  // Let the entire retained layout determine the proxy's bounds, including
  // themed minimum sizes and groups which open after the card was embedded.
  setMinimumSize(0, 0); setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  // The Surface Output and Material nodes listing their outputs as rows have no subtitle
  // line, so their rows start right under the title.
  const bool no_subtitle = node_.kind == core::PropertyGraphNodeKind::shader_output ||
      core::graph_shader_named_outputs(node_.kind);
  const int top = no_subtitle ? 46 : 72;
  auto* body = new QVBoxLayout(this); body->setContentsMargins(20, top + modeOffset(node_.kind), 20, 20);
  body->setSizeConstraint(QLayout::SetFixedSize);
  // Material nodes are standard-width cards (cardWidth, as painted cards); their rows fit it.
  // The Surface Output is one grid cell (NodeGraphCanvas::gridSpacing) wider, so its long
  // labels and color rows fit.
  constexpr int kSurfaceOutputExtraWidth = 55;
  const int extra = node_.kind == core::PropertyGraphNodeKind::shader_output ? kSurfaceOutputExtraWidth : 0;
  if (core::graph_is_shader(node_.kind)) controls->setFixedWidth(int(cardWidth) + 2 * int(margin) - 40 + extra);
  else controls->setMinimumWidth(296);
  body->addWidget(controls); controls->show(); resizeNoise();
}

void NodeGraphNode::setThumbnail(QImage image) {
  if (!noise_controls_ || image.cacheKey() == thumbnail_key_) return;
  thumbnail_key_ = image.cacheKey();
  if (!thumbnail_) {
    if (image.isNull()) return;
    thumbnail_ = new QLabel(this);
    thumbnail_->setObjectName(QStringLiteral("shaderTextureThumbnail"));
    thumbnail_->setAlignment(Qt::AlignCenter);
    static_cast<QVBoxLayout*>(layout())->addWidget(thumbnail_);
  }
  thumbnail_->setVisible(!image.isNull());
  if (!image.isNull()) {
    // The controls' width; tall images stop at a square.
    const int edge = noise_controls_->minimumWidth();
    thumbnail_->setPixmap(QPixmap::fromImage(image.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
  }
  resizeNoise();
}

void NodeGraphNode::resizeNoise() {
  if (!noise_controls_) return;
  layout()->invalidate(); layout()->activate();
  update(); if (geometryChanged) geometryChanged();
}

void NodeGraphNode::hoverConnection(std::optional<QPointF> scene_point) {
  if (property_controls_) {
    property_controls_->hoverConnection(scene_point ? std::optional{*scene_point -
        QPointF(node_.position.x - margin, node_.position.y - margin) - property_controls_->pos()} : std::nullopt);
    return;
  }
  if (connectionHover) connectionHover(scene_point ? std::optional{*scene_point -
      QPointF(node_.position.x - margin, node_.position.y - margin) - noise_controls_->pos()} : std::nullopt);
}

bool NodeGraphNode::acceptsConnection(std::size_t port, const NodeGraphNode& source, std::string_view socket) const {
  if (core::graph_is_shader(node().kind) || core::graph_is_shader(source.node().kind))
    return graph_port_accepts_shader(inputType(port), source.outputType(socket));
  return graph_port_accepts(inputType(port), source.outputType(socket));
}

QString NodeGraphNode::outputType(std::string_view socket) const {
  for (const auto& spec : groupOutputs) if (socket == spec.id.text() || node_.kind == core::PropertyGraphNodeKind::group_value)
    return QString::fromUtf8(core::graph_socket_type_name(spec.type).data());
  return graph_output_type(node_, property_specs_, socket, inspected_);
}

void NodeGraphNode::setMaterialGraph(bool material) {
  if (material_graph_ == material) return;
  material_graph_ = material;
  if (node_.kind != core::PropertyGraphNodeKind::sample_field) return;
  for (std::size_t port = 0; port < fields_.size(); ++port)
    if (fields_[port]) fields_[port]->setVisible(!material && core::graph_number_input(node_.kind, port) && !node_.inputs[port]);
  update();
}

QString NodeGraphNode::inputType(std::size_t port) const {
  if (material_graph_ && node_.kind == core::PropertyGraphNodeKind::sample_field && port == 0) return "Vector3";
  return port < groupInputs.size() ? QString::fromUtf8(core::graph_socket_type_name(groupInputs[port].type).data()) : graph_input_type(node_, port, property_specs_);
}

QString NodeGraphNode::inputSocketType(std::size_t port) const {
  return port < connected_input_types_.size() && !connected_input_types_[port].isEmpty() ? connected_input_types_[port] : inputType(port);
}

bool NodeGraphNode::setConnectedInputTypes(std::vector<QString> types) {
  if (connected_input_types_ == types) return false;
  connected_input_types_ = std::move(types); update(); return true;
}

QRectF NodeGraphNode::sceneBodyRect() const { return {node_.position.x, node_.position.y, width() - 2 * margin, height() - 2 * margin}; }

QPointF NodeGraphNode::outputPosition() const { return {sceneBodyRect().right(), node_.position.y + 46}; }

std::vector<std::string> NodeGraphNode::outputSockets() const {
  if (!core::graph_node_type(node_.kind)->has_output) return {};
  if (groupOutputRect) {
    std::vector<std::string> result;
    for (const auto& spec : groupOutputs) result.push_back(node_.kind == core::PropertyGraphNodeKind::group_value ? "" : spec.id.text());
    return result;
  }
  if (!property_controls_) return {""};
  std::vector<std::string> result; for (const auto& spec : property_specs_) result.push_back(spec.id); return result;
}

std::optional<QPointF> NodeGraphNode::outputPosition(std::string_view socket) const {
  if (!core::graph_node_type(node_.kind)->has_output) return {};
  if (groupOutputRect) {
    if (const auto rect = groupOutputRect(socket))
      return QPointF(sceneBodyRect().right(), node_.position.y - margin + noise_controls_->y() + rect->center().y());
    return {};
  }
  if (!property_controls_) return socket.empty() ? std::optional{outputPosition()} : std::nullopt;
  if (const auto rect = property_controls_->socketRect(socket))
    return QPointF(sceneBodyRect().right(), node_.position.y - margin + property_controls_->y() + rect->center().y());
  return {};
}

void NodeGraphNode::setConnectedOutputs(std::set<std::string> outputs) { connected_outputs_ = std::move(outputs); }

std::optional<QPointF> NodeGraphNode::inputPosition(std::size_t port) const {
  if (!core::graph_input_active(node_.kind, port)) return {};
  if (material_graph_ && node_.kind == core::PropertyGraphNodeKind::sample_field && port != 0) return {};
  if (((!property_controls_ || core::graph_is_query(node_.kind)) && !noise_controls_) || node_.kind == core::PropertyGraphNodeKind::read_at_time)
    return input(node_, port);
  if (const auto rect = inputFieldRect(port)) return QPointF(node_.position.x, rect->center().y());
  return {};
}

std::optional<QRectF> NodeGraphNode::inputFieldRect(std::size_t port) const {
  if (port >= core::graph_input_count(node_) || !core::graph_input_active(node_.kind, port)) return {};
  const QPointF origin(node_.position.x - margin, node_.position.y - margin);
  if (property_controls_ && !core::graph_is_query(node_.kind)) {
    if (const auto rect = property_controls_->socketRect(node_.input_properties[port])) return rect->translated(origin + property_controls_->pos());
    return {};
  }
  if (noise_controls_) {
    if (noiseInputRect) if (const auto rect = noiseInputRect(port)) return rect->translated(origin + noise_controls_->pos());
    return {};
  }
  if (port < fields_.size()) if (const auto* row = fields_[port]; row && row->isVisibleTo(this)) return QRectF(row->geometry()).translated(origin);
  if (port < booleans.size()) if (const auto* field = booleans[port]; field && field->isVisibleTo(this)) return QRectF(field->geometry()).translated(origin);
  if (port < strings.size()) if (const auto* field = strings[port]; field && field->isVisibleTo(this)) return QRectF(field->parentWidget()->geometry()).translated(origin);
  // Linked and typed-only inputs use the same row target as editable defaults.
  return QRectF(node_.position.x + 12, input(node_, port).y() - 17, sceneBodyRect().width() - 24, 34);
}

void NodeGraphNode::refreshReference(const core::Document& doc, const core::Uuid& owner) {
  if (track_refresh_) {
    track_refresh_(node_);
    property_specs_ = core::graph_query_outputs(node_.kind);
    if (property_controls_) property_controls_->refresh(property_specs_, node_, connected_outputs_);
    return;
  }
  if (!mode_) return;
  references_->refresh(node_.reference);
  property_specs_.clear();
  if (core::graph_is_query(node_.kind)) property_specs_ = core::graph_query_outputs(node_.kind);
  else if (const auto target = core::resolve_graph_reference(doc, owner, node_.reference))
    property_specs_ = core::graph_node_properties(doc, *target, node_);
  property_controls_->refresh(property_specs_, node_, connected_outputs_);
}

void NodeGraphNode::setInspection(std::optional<core::GraphValue> value, std::string_view socket) {
  if (!property_controls_ && !inspected_ && !value) return;
  // Geometry may change every frame while the card's result label does
  // not. Retain the new result without repainting an unchanged profile panel.
  if (!property_controls_ && inspected_ && value && inspected_->index() == value->index() &&
      core::graph_value_text(*inspected_) == core::graph_value_text(*value)) {
    inspected_ = std::move(value); return;
  }
  if (property_controls_) { property_controls_->setInspection(socket, value); update(); }
  else {
    inspected_ = std::move(value);
    // Only the result label changes. Repainting a whole proxy also rerenders
    // every embedded control, including tall native profiles and Cloner rows.
    if (core::graph_node_type(node_.kind)->has_output)
      update(QRect(margin + 12, margin + 32, width() - 2 * margin - 24, 28));
  }
}

int NodeGraphNode::modeOffset(core::PropertyGraphNodeKind kind) {
  return core::graph_has_reference(kind) && kind != core::PropertyGraphNodeKind::write_property ? 80 : core::graph_has_modes(kind) ? 40 : 0;
}

int NodeGraphNode::inputOffset(core::PropertyGraphNodeKind kind) {
  return modeOffset(kind) + (core::graph_is_query(kind) ? 128 : 0);
}

int NodeGraphNode::outputsTop(core::PropertyGraphNodeKind kind) {
  return core::graph_is_query(kind) ? 76 + inputOffset(kind) + 40 * core::graph_node_type(kind)->input_count : 196 + modeOffset(kind);
}

double NodeGraphNode::bodyHeight(core::PropertyGraphNodeKind kind) {
  if (kind == core::PropertyGraphNodeKind::output_geometry || kind == core::PropertyGraphNodeKind::output_particles || kind == core::PropertyGraphNodeKind::viewer) return 110;
  if (core::graph_has_reference(kind)) return modeOffset(kind) + 380;
  if (kind == core::PropertyGraphNodeKind::noise) return 326;
  if (core::graph_has_input_values(kind)) return modeOffset(kind) + 74 + 40 * core::graph_node_type(kind)->input_count;
  return modeOffset(kind) + (kind == core::PropertyGraphNodeKind::number || kind == core::PropertyGraphNodeKind::integer || kind == core::PropertyGraphNodeKind::boolean || kind == core::PropertyGraphNodeKind::geometry_output || kind == core::PropertyGraphNodeKind::string ? 110 : 68);
}

QRectF NodeGraphNode::bodyRect(const core::PropertyGraphNode& node) {
  return {node.position.x, node.position.y, cardWidth, bodyHeight(node.kind)};
}

QPointF NodeGraphNode::output(const core::PropertyGraphNode& node) { return {node.position.x + cardWidth, node.position.y + 46}; }

QPointF NodeGraphNode::input(const core::PropertyGraphNode& node, std::size_t port) {
  // At Time: one Time socket between the reference pickers and the property list.
  if (node.kind == core::PropertyGraphNodeKind::read_at_time) return {node.position.x, node.position.y + modeOffset(node.kind) + 160};
  const int compact = node.kind == core::PropertyGraphNodeKind::write_property ? 40 : 0;
  return {node.position.x, node.position.y + inputOffset(node.kind) + (core::graph_has_reference(node.kind) ? 250 - compact + 30 * port : 85 + 40 * port)};
}

bool NodeGraphNode::fieldAt(QPointF point) const {
  const auto contains = [this, point](const QWidget* field) {
    // Sampling rows belong to nested, possibly folded groups, not the card.
    return field && field->isVisibleTo(this) && QRectF(field->mapTo(this, QPoint{}), field->size()).contains(point);
  };
  if (contains(property_controls_)) return true;
  if (contains(noise_controls_)) {
    // Only an actual control is a field: captions, output labels and the gaps between
    // rows drag the card like its painted body.
    const auto local = noise_controls_->mapFrom(this, point.toPoint());
    for (auto* hit = noise_controls_->childAt(local); hit && hit != noise_controls_; hit = hit->parentWidget()) {
      const auto name = hit->objectName();
      const bool container = qobject_cast<QLabel*>(hit) || name == QStringLiteral("nodeGraphPrimitiveRow") ||
          name == QStringLiteral("nodeGraphSectionBody") || name == QStringLiteral("attributeSection");
      if (!container) return true;
    }
  }
  for (auto* row : fields_) if (contains(row)) return true;
  for (auto* field : reference_controls_) if (contains(field)) return true;
  return false;
}

void NodeGraphNode::refresh(const core::PropertyGraphNode& node, bool selected, double frame, double fps, QString diagnostic) {
  const bool clock_changed = (frame_ != frame || fps_ != fps) &&
      (node.kind == core::PropertyGraphNodeKind::time_frame || node.kind == core::PropertyGraphNodeKind::time_seconds ||
       node.kind == core::PropertyGraphNodeKind::time_fps);
  // Native controls invalidate their own changed fields and layout. Their
  // sampled values do not change the card's background, title, or sockets.
  const bool card_changed = core::graph_is_native(node.kind)
      ? node_.kind != node.kind || node_.native_type != node.native_type || node_.name != node.name ||
        node_.settings_source != node.settings_source || node_.inputs != node.inputs ||
        node_.input_outputs != node.input_outputs || node_.input_properties != node.input_properties
      : node_ != node;
  const bool repaint = clock_changed || card_changed || selected_ != selected || diagnostic_ != diagnostic;
  node_ = node; selected_ = selected; frame_ = frame; fps_ = fps; diagnostic_ = std::move(diagnostic);
  for (std::size_t port = 0; port < fields_.size(); ++port) if (fields_[port]) {
    const bool literal = node.kind == core::PropertyGraphNodeKind::number || node.kind == core::PropertyGraphNodeKind::integer;
    const bool active = core::graph_number_input(node.kind, port);
    const bool shading = material_graph_ && node.kind == core::PropertyGraphNodeKind::sample_field;
    fields_[port]->setVisible(!shading && (literal || (active && !node.inputs[port])));
    if (active) {
      auto* field = fields_[port]->editor();
      field->setFieldLabel(QString::fromUtf8(core::graph_input_label(node.kind, port).data()));
      field->setDefaultValue(core::graph_input_defaults(node.kind)[port]);
    }
  }
  for (std::size_t port = 0; port < booleans.size(); ++port) if (booleans[port])
    booleans[port]->setVisible(node.kind == core::PropertyGraphNodeKind::boolean || (core::graph_boolean_input(node.kind, port) && !node.inputs[port]));
  for (std::size_t port = 0; port < strings.size(); ++port) if (strings[port])
    strings[port]->parentWidget()->setVisible(node.kind == core::PropertyGraphNodeKind::string || (core::graph_string_input(node.kind, port) && !node.inputs[port]));
  if (property_controls_) {
    if (modeField) modeField->setVisible(node.kind != core::PropertyGraphNodeKind::write_property);
    const int offset = modeOffset(node.kind);
    references_->move(20, 72 + offset);
    layout()->setContentsMargins(20, outputsTop(node.kind), 20, 20);
  }
  const QSize size(cardWidth + 2 * margin, bodyHeight(node.kind) + 2 * margin);
  if (!noise_controls_ && !property_controls_ && this->size() != size) setFixedSize(size);
  const auto instance = node_.settings_source.empty() ? QString{} :
      "\nInstance: shared settings and animation; independent input connections. Source: " + QString::fromStdString(node_.settings_source.text());
  const auto primitive = core::graph_native_type(node_);
  const auto family = primitive ? QString::fromStdString(primitive->label) : QString::fromUtf8(core::graph_family_label(node_.kind).data());
  const auto accessible = node_graph_card_title(node_);
  if (accessibleName() != accessible) setAccessibleName(accessible);
  const auto query = core::graph_is_raycast(node.kind) ?
      "\nAnimation-sampled target subtree before graph writes. Rays intersect canonical curves, not stroke outlines.\nWorld origin/angle/distance; 0° = +X, 90° = +Y. Normal faces the ray.\nSamples the last enabled stroke/fill entry at the hit; colors include entry opacity, before compositing/effects.\nOn miss: Hit=false, distance=max, position=ray end; other surface data is empty/zero." : node.kind == core::PropertyGraphNodeKind::sample_field && material_graph_ ? "" :
      node.kind == core::PropertyGraphNodeKind::sample_field ?
      "\nSample an existing Field before graph writes, in document-world coordinates.\nWeight includes native animation, inversion and remapping; disabled Fields return zero.\nMember Index/Count and Random ID are floored. Selection Sets use the graph owner's member identity; points carry no curve provenance." : "";
  const auto help = node.kind == core::PropertyGraphNodeKind::sample_field && material_graph_ ?
      "\n" + attribute_tooltip(QStringLiteral("NodeGraphMaterialSampleField")) : QString{};
  const auto tip = (diagnostic_.isEmpty() ? accessible + "\n" + family + help + query : diagnostic_) + instance;
  if (toolTip() != tip) setToolTip(tip);
  if (repaint) update();
}

bool NodeGraphNode::eventFilter(QObject* object, QEvent* event) {
  if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape)
    for (auto* field : strings) if (field && object == field) {
      field->setText(field->property("vectoGraphShownText").toString()); field->setModified(false); field->clearFocus(); return true;
    }
  return QWidget::eventFilter(object, event);
}

void NodeGraphNode::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  if (modeField && core::graph_is_vector_math(node_.kind)) modeField->resize(width() - 40, modeField->height());
  if (auto* proxy = graphicsProxyWidget()) {
    // QWidget::setFixedSize changes its constraints without propagating them to
    // the proxy. Its old maximum otherwise clips taller modes and open groups.
    proxy->setMinimumSize(minimumSize()); proxy->setMaximumSize(maximumSize());
    proxy->resize(size());
  }
  if (geometryChanged) geometryChanged();
}

void NodeGraphNode::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing); p.translate(margin, margin);
  const auto cardWidth = width() - 2 * margin;
  const QRectF body(0, 0, cardWidth, height() - 2 * margin);
  paint_node_graph_card(p, body, node_.kind, accessibleName(), selected_, !diagnostic_.isEmpty(), *this);
  const auto* type = core::graph_node_type(node_.kind);
  const auto drawSocket = [&](QPointF point, const QString& type) { paint_node_graph_socket(p, point, type, *this); };
  if (property_controls_) {
    p.setPen(theme_color(QColor("#929292"))); p.drawText(QRectF(12, 32, cardWidth - 24, 22), Qt::AlignVCenter,
         node_.kind == core::PropertyGraphNodeKind::write_property ? "Write connected properties" : core::graph_is_raycast(node_.kind) ? "Sample target curves · World ray" : node_.kind == core::PropertyGraphNodeKind::sample_field ? (material_graph_ ? "Sample Field · shaded point" : "Sample Field · World point") :
         track_refresh_ ? "Read a motion track" : "Read object properties");
  } else if (type->has_output && !groupOutputRect) {
    const auto label = node_graph_card_output_text(node_, inspected_, frame_, fps_);
    p.setPen(theme_color(QColor("#CCCCCC"))); p.drawText(QRectF(12, 32, cardWidth - 24, 28), Qt::AlignRight | Qt::AlignVCenter,
        p.fontMetrics().elidedText(label, Qt::ElideRight, cardWidth - 24));
  } else if (node_.kind == core::PropertyGraphNodeKind::group_input || node_.kind == core::PropertyGraphNodeKind::group_output) {
    const QString hint = node_.kind == core::PropertyGraphNodeKind::group_input ? "Drop input wires to add sockets" : "Drop output wires to add sockets";
    p.setPen(theme_color(QColor("#929292"))); p.drawText(QRectF(12, 32, cardWidth - 24, 22), Qt::AlignVCenter,
        p.fontMetrics().elidedText(hint, Qt::ElideRight, cardWidth - 24));
  } else if (!groupOutputRect && node_.kind != core::PropertyGraphNodeKind::shader_output) {
    p.setPen(theme_color(QColor("#929292"))); p.drawText(QRectF(12, 32, cardWidth - 24, 22), Qt::AlignVCenter,
        node_.kind == core::PropertyGraphNodeKind::viewer ? "Preview connected value" :
         node_.kind == core::PropertyGraphNodeKind::output_particles ? "Publish owner's particle population" :
         node_.kind == core::PropertyGraphNodeKind::output_geometry ? "Replace attached object's geometry" : "Local object properties");
  }
  // Painting, wires, and hit-testing share the same socket positions, including
  // the named rows on group placements and Group Input nodes.
  for (const auto& socket : outputSockets()) if (const auto point = outputPosition(socket))
    drawSocket(*point - QPointF(node_.position.x, node_.position.y), outputType(socket));
  for (std::size_t port = 0; port < core::graph_input_count(node_); ++port) {
    const auto point = inputPosition(port); if (!point) continue;
    const auto at = *point - QPointF(node_.position.x, node_.position.y);
    if (material_graph_ && node_.kind == core::PropertyGraphNodeKind::sample_field) {
      p.setPen(theme_color(QColor("#CCCCCC"))); p.drawText(QRectF(12, at.y() - 14, cardWidth - 24, 28), Qt::AlignVCenter,
          QStringLiteral("Position"));
    } else if (node_.kind == core::PropertyGraphNodeKind::read_at_time) {
      p.setPen(theme_color(QColor("#CCCCCC"))); p.drawText(QRectF(12, at.y() - 14, cardWidth - 24, 28), Qt::AlignVCenter,
          QStringLiteral("Time (s)"));
    } else if ((!property_controls_ || core::graph_is_query(node_.kind)) && !noise_controls_ && (!type->has_output || core::graph_input(node_, port) || (!core::graph_number_input(node_.kind, port) && !core::graph_boolean_input(node_.kind, port) && !core::graph_string_input(node_.kind, port)))) {
      const auto label = QString::fromUtf8(core::graph_input_label(node_.kind, port).data());
      p.setPen(theme_color(QColor("#CCCCCC"))); p.drawText(QRectF(12, at.y() - 14, cardWidth - 24, 28), Qt::AlignVCenter, label);
    }
    drawSocket(at, inputSocketType(port));
  }
}

void NodeGraphNode::syncItems(QComboBox* combo, const std::vector<std::pair<QString, QString>>& items) {
  bool same = combo->count() == static_cast<int>(items.size());
  for (int i = 0; same && i < combo->count(); ++i) same = combo->itemText(i) == items[i].first && combo->itemData(i).toString() == items[i].second;
  if (same) return;
  combo->clear(); for (const auto& [label, id] : items) combo->addItem(label, id);
}

void NodeGraphNode::setTrackControls(QWidget* controls, std::function<void(const core::PropertyGraphNode&)> refresh) {
  for (auto* field : {static_cast<QWidget*>(mode_), static_cast<QWidget*>(target_), static_cast<QWidget*>(path_)})
    if (field) field->hide();
  // The Hold input (and a Track Sample's Solved Point) sit on their socket rows, the picker in the object reference's place.
  for (std::size_t port = 0; port < booleans.size(); ++port)
    if (booleans[port] && (port == 0 || core::graph_node_family(node_.kind) == core::PropertyGraphNodeKind::track_sample))
      booleans[port]->move(20, 68 + inputOffset(node_.kind) + 40 * static_cast<int>(port));
  controls->setParent(this);
  controls->setGeometry(12 + margin, 104 + margin + modeOffset(node_.kind), 196, 34);
  controls->show();
  reference_controls_.push_back(controls);
  track_refresh_ = std::move(refresh);
  track_refresh_(node_);
}

void NodeGraphNode::createReferenceControls() {
  references_ = new NodeGraphReferenceControls(this);
  references_->setGeometry(12 + margin, 64 + margin + modeOffset(node_.kind), 196, 114);
  references_->changed = [this](auto reference) { if (referenceChanged) referenceChanged(reference); };
  references_->referenceName = [this](const auto& id) { return referenceName ? referenceName(id) : QString{}; };
  mode_ = references_->mode; path_ = references_->path; target_ = references_->target;
  reference_controls_.push_back(references_);
}

}  // namespace vecto::ui::windows
