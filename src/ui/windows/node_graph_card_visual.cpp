#include "node_graph_card_visual.hpp"
#include "../desktop/timeline_dock.hpp"
#include "desktop_harness_window.hpp"
#include "node_graph_panel.hpp"
#include "node_graph_card_schema.hpp"
#include "ui_theme_palette.hpp"
#include "motion_path_evidence_platform.hpp"
#include "field_target_options.hpp"
#include "collapsible_attribute_section.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_modeling.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QProcess>
#include <QtCore/QJsonArray>
#include <QtGui/QPainter>
#include <QtWidgets/QLayout>
#include <QtWidgets/QTabWidget>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto_desktop {
namespace {
struct CardVisualTarget {
  vecto::core::Uuid node; std::string field, name;
  std::optional<vecto::core::Uuid> peer{};
  std::vector<vecto::core::Uuid> path{};
};
bool append_socket_card_targets(vecto::core::EditorServices& editor, const vecto::core::NodeGraphRef& ref,
    std::vector<CardVisualTarget>& targets) {
  using namespace vecto::core; using namespace vecto::ui::windows; using K = PropertyGraphNodeKind;
  const auto check = [](ActionResult result) { if (!result.ok) std::fprintf(stderr, "Socket fixture: %s\n", result.message.c_str()); return result.ok; };
  auto graph = *node_graph(editor.session.document(), ref);
  PropertyGraphNode vector; vector.id = make_uuid_v7(); vector.kind = K::vector2; vector.position = {2400, 0}; graph.nodes.push_back(vector);
  if (!check(editor.node_graphs.replace_node_graph(ref, graph)) || !check(editor.node_graphs.group_graph_selection(ref, {vector.id}, "A1 Interface"))) return false;
  const auto group = node_graph(editor.session.document(), ref)->nodes.back();
  const NodeGraphRef inside{ref.owner, ref.tag, {group.id}};
  if (!check(editor.node_graphs.expose_graph_node_input(inside, vector.id, 0)) || !check(editor.node_graphs.expose_graph_node_output(inside, vector.id, {}))) return false;
  const auto definition = *editor.session.document().find_node_group(group.group_definition);
  targets.push_back({group.id, "socket." + definition.group_inputs.front().id.text(), "group"});
  for (const auto& node : definition.nodes) if (node.kind == K::group_input || node.kind == K::group_output) {
    const auto fields = node_graph_socket_rows(editor.session.document(), node).fields(0);
    targets.push_back({node.id, fields.empty() ? std::string{} : fields.front().id, std::string(graph_node_type(node.kind)->id), {}, {group.id}});
  }
  graph = *node_graph(editor.session.document(), ref);
  const auto append = [&](PropertyGraphNode node, std::string name) {
    node.position = {3000. + 400. * double(graph.nodes.size()), 0};
    const auto presentation = node_graph_socket_rows(editor.session.document(), node);
    std::string field;
    for (std::size_t port = 0; port < presentation.inputs.size(); ++port) {
      const auto fields = presentation.fields(port); if (!fields.empty()) { field = fields.front().id; break; }
    }
    if (node.kind == K::geometry_property) field = "@geometry-property";
    if (node.kind == K::clip_timing) field = "@reference";
    targets.push_back({node.id, field, std::move(name)}); graph.nodes.push_back(std::move(node));
  };
  PropertyGraphNode value; value.id = make_uuid_v7(); value.kind = K::group_value;
  value.value_socket = make_graph_socket(GraphSocketType::number, "Default"); configure_graph_socket_node(value, std::span{&*value.value_socket, 1}); append(value, "group_value");
  for (const auto type : {GraphSocketType::color, GraphSocketType::boolean, GraphSocketType::string, GraphSocketType::enumeration}) {
    value.id = make_uuid_v7(); value.integer = static_cast<std::int64_t>(type); value.value_socket = make_graph_socket(type, std::string(graph_socket_type_name(type)));
    if (type == GraphSocketType::enumeration) { value.value_socket->choices = "First|Second"; value.value_socket->initial = std::string("First"); }
    configure_graph_socket_node(value, std::span{&*value.value_socket, 1}); append(value, "group_value-" + value.value_socket->name);
  }
  auto [begin, end] = make_graph_loop(); append(begin, "loop_begin"); append(end, "loop_end");
  for (const auto& type : kGraphNodeTypes) if (graph_is_modeling(type.kind) || type.kind == K::set_point_position || type.kind == K::geometry_property || type.kind == K::clip_timing) {
    PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = type.kind;
    if (graph_is_modeling(node.kind)) configure_graph_modeling(node); else if (graph_has_loop_controls(node.kind)) configure_graph_loop(node);
    append(node, std::string(type.id));
    if (type.kind == K::clip_timing) targets.push_back({node.id, "@outputs", "clip_timing-outputs"});
  }
  return check(editor.node_graphs.replace_node_graph(ref, graph));
}
bool save_family_comparisons(const QString& output, const QString& theme, const std::vector<CardVisualTarget>& targets) {
  for (std::size_t first = 0; first < targets.size(); first += 6) {
    std::vector<std::pair<QImage, QImage>> rows; int width = 0, height = 30;
    for (std::size_t i = first; i < std::min(first + 6, targets.size()); ++i) {
      const auto name = theme + "-" + QString::fromStdString(targets[i].name);
      QImage idle(output + "/" + name + "-idle-field.png");
      QImage live(output + "/" + name + (targets[i].field.empty() ? "-selected-field.png" : "-engaged-field.png"));
      if (idle.isNull() || live.isNull()) return false;
      idle.setDevicePixelRatio(1); live.setDevicePixelRatio(1);
      width = std::max(width, idle.width() + live.width() + 30); height += std::max(idle.height(), live.height()) + 30;
      rows.emplace_back(std::move(idle), std::move(live));
    }
    QImage sheet(width, height, QImage::Format_ARGB32_Premultiplied); sheet.fill(QColor("#686868"));
    QPainter painter(&sheet); painter.setPen(Qt::white); painter.drawText(10, 20, theme + " — idle / engaged (or selected)");
    int y = 30;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto& [idle, live] = rows[i]; painter.drawText(10, y + 16, QString::fromStdString(targets[first + i].name)); y += 22;
      painter.drawImage(10, y, idle); painter.drawImage(20 + idle.width(), y, live); y += std::max(idle.height(), live.height()) + 8;
    }
    painter.end();
    if (!sheet.save(output + "/" + theme + "-comparison-" + QString::number(first / 6 + 1) + ".png")) return false;
  }
  return true;
}
bool append_reference_card_targets(vecto::core::EditorServices& editor, const vecto::core::NodeGraphRef& ref,
    std::vector<CardVisualTarget>& targets) {
  using namespace vecto::core;
  auto graph = *node_graph(editor.session.document(), ref);
  for (const auto& type : kGraphNodeTypes) {
    if (!graph_has_target(type.kind) || type.kind == PropertyGraphNodeKind::clip_timing) continue;
    PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = type.kind;
    node.position = {3000. + 400. * double(graph.nodes.size()), 0};
    node.input_values = graph_input_defaults(node.kind);
    const std::string name(type.id);
    targets.push_back({node.id, graph_samples_track(node.kind) ? "@track" : "@reference", name});
    if (type.kind == PropertyGraphNodeKind::read_animated || type.kind == PropertyGraphNodeKind::write_property || type.kind == PropertyGraphNodeKind::track_sample)
      targets.push_back({node.id, "@outputs", name + "-sockets"});
    if (type.kind == PropertyGraphNodeKind::sample_field)
      targets.push_back({node.id, "input.0", name + "-numeric"});
    graph.nodes.push_back(std::move(node));
  }
  return editor.node_graphs.replace_node_graph(ref, graph).ok;
}
bool append_noise_card_targets(vecto::core::EditorServices& editor, const vecto::core::NodeGraphRef& ref,
    std::vector<CardVisualTarget>& targets) {
  using namespace vecto::core;
  auto graph = *node_graph(editor.session.document(), ref);
  PropertyGraphNode number; number.id = make_uuid_v7(); number.kind = PropertyGraphNodeKind::number;
  number.number = .6; number.position = {2700, 0};
  PropertyGraphNode noise; noise.id = make_uuid_v7(); noise.kind = PropertyGraphNodeKind::noise;
  noise.position = {3000, 0}; noise.input_values = graph_input_defaults(noise.kind);
  noise.inputs.resize(kGraphNoiseInputCount); noise.inputs[graph_noise_input_port("roughness")] = number.id;
  graph.nodes.push_back(number); graph.nodes.push_back(noise);
  targets = {{noise.id, "noise_output", "noise-output"}, {noise.id, "noise.frequency", "noise-scale"},
      {noise.id, "noise.rotation", "noise-rotation"}};
  return editor.node_graphs.replace_node_graph(ref, graph).ok;
}
bool append_field_card_targets(vecto::core::EditorServices& editor, const vecto::core::NodeGraphRef& ref,
    std::vector<CardVisualTarget>& targets) {
  using namespace vecto::core;
  auto graph = *node_graph(editor.session.document(), ref);
  PropertyGraphNode path, linear; path.id = make_uuid_v7(); linear.id = make_uuid_v7();
  if (!configure_graph_native(path, "field.path") || !configure_graph_native(linear, "field.linear")) return false;
  path.position = {3000, 0}; linear.position = {3400, 0};
  const auto reference = graph_native_property_index(path, kFieldPathReference);
  if (reference < path.native_values.size()) path.native_values[reference] = ref.owner.text();
  graph.nodes.push_back(path); graph.nodes.push_back(linear);
  targets = {{path.id, std::string(kFieldPathReference), "field-path-reference"}, {path.id, std::string(kFieldKind), "field-path-kind"},
      {linear.id, "@profiles", "field-linear-profile"}};
  if (editor.node_graphs.replace_node_graph(ref, graph).ok) return true;
  graph.nodes[graph.nodes.size() - 2].native_values[reference] = std::string{};
  return editor.node_graphs.replace_node_graph(ref, graph).ok;
}
void append_card_family_targets(vecto::core::NodeGraphTag& graph, std::vector<CardVisualTarget>& targets) {
  using namespace vecto::core;
  using namespace vecto::ui::windows;
  std::vector<PropertyGraphNodeKind> families;
  for (const auto& type : kGraphNodeTypes) {
    const auto family = graph_node_family(type.kind);
    if (!painted_card_kind(type.kind) || painted_native_card(type.kind) || node_graph_socket_card(type.kind) ||
        std::ranges::find(families, family) != families.end()) continue;
    families.push_back(family);
    PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = type.kind;
    node.input_values = graph_input_defaults(node.kind); node.number = 12; node.integer = 7;
    node.boolean_values[0] = true; node.string_values[0] = "Painted card"; node.vector_values[0] = {12, 24};
    if (graph_is_native(node.kind) && !configure_graph_native(node, type.id)) std::abort();
    if (node.kind == PropertyGraphNodeKind::curve_map) node.shape_profile = default_curve_map_profile();
    node.name = std::string(graph_family_label(node.kind)); node.position = {1800. + 320. * double(families.size()), 0};
    std::string field;
    const auto fields = node_graph_card_fields(node); const auto native_visible = graph_native_visible_properties(node);
    for (std::size_t i = 0; i < fields.size(); ++i) {
      const auto& candidate = fields[i];
      if (graph_is_native(node.kind) ? !native_visible[i] : !node_graph_card_field_visible(node, candidate)) continue;
      if (field.empty() || field == "mode") field = candidate.spec.id;
      if (field != "mode") break;
    }
    if (node.kind == PropertyGraphNodeKind::curve_map) field = "@profiles";
    targets.push_back({node.id, field, std::string(type.id)}); graph.nodes.push_back(std::move(node));
  }
}
void append_checkbox_targets(vecto::core::NodeGraphTag& graph, std::vector<CardVisualTarget>& targets) {
  using namespace vecto::core;
  using namespace vecto::ui::windows;
  for (const auto id : {"boolean", "and", "symmetry"}) {
    PropertyGraphNode prototype;
    const auto type = std::ranges::find(kGraphNodeTypes, std::string_view{id}, &GraphNodeType::id);
    if (type == kGraphNodeTypes.end()) std::abort();
    prototype.kind = type->kind; prototype.name = type->label;
    if (graph_is_native(prototype.kind) && !configure_graph_native(prototype, id)) std::abort();
    const auto fields = node_graph_card_fields(prototype); const auto visible = graph_native_visible_properties(prototype);
    std::string field;
    for (std::size_t i = 0; i < fields.size(); ++i)
      if (std::holds_alternative<bool>(fields[i].spec.initial) && (!graph_is_native(prototype.kind) || visible[i])) {
        field = fields[i].spec.id; break;
      }
    if (field.empty()) std::abort();
    for (const auto state : {"checked", "unchecked", "mixed"}) {
      auto node = prototype; node.id = make_uuid_v7(); node.position = {1800. + 320. * double(targets.size()), 0};
      const auto set = [&](PropertyGraphNode& target, bool value) {
        if (graph_is_native(target.kind)) target.native_values[graph_native_property_index(target, field)] = value;
        else target.boolean_values[0] = value;
      };
      set(node, std::string_view{state} != "unchecked");
      CardVisualTarget target{node.id, field, std::string{id} + "-" + state}; graph.nodes.push_back(node);
      if (std::string_view{state} == "mixed") {
        auto peer = node; peer.id = make_uuid_v7(); peer.position.y = 2000; set(peer, false);
        target.peer = peer.id; graph.nodes.push_back(std::move(peer));
      }
      targets.push_back(std::move(target));
    }
  }
}
void append_zoom_targets(vecto::core::NodeGraphTag& graph, std::vector<CardVisualTarget>& targets) {
  std::vector<CardVisualTarget> families, checks;
  append_card_family_targets(graph, families); append_checkbox_targets(graph, checks);
  for (auto target : families) {
    if (target.name == "number" || target.name == "format" || target.name == "curve_map" || target.name == "add") {
      if (target.name == "add") target.field = "mode";
      targets.push_back(std::move(target));
    }
  }
  for (auto target : checks)
    if (target.name == "and-checked" || target.name == "and-mixed" ||
        target.name == "symmetry-checked" || target.name == "symmetry-mixed") targets.push_back(std::move(target));
}
}
namespace {
void proxy_pan_visual(DesktopHarnessWindow& window, const QString& output) {
  using namespace vecto::core;
  using namespace vecto::ui::windows;
  const auto fail = [](const char* text) { std::fprintf(stderr, "Proxy pan visual: %s\n", text); QApplication::exit(1); };
  auto& editor = window.editor();
  if (!editor.creation.create_rectangle().ok || !editor.node_graphs.add_node_graphs().ok) { fail("owner"); return; }
  const auto owner = *editor.session.selection().primary;
  auto graph = editor.session.document().object_of(owner)->node_graphs.front();
  const NodeGraphRef ref{owner, graph.id};
  auto writer = graph.nodes.back(); writer.position = {240, 40}; writer.inputs.assign(writer.inputs.size(), {});
  graph.nodes = {writer};
  if (!editor.node_graphs.replace_node_graph(ref, graph).ok) { fail("graph"); return; }
  window.resize(1400, 800); window.move(10, 10);
  window.workspace().animation_mode = true; window.workspace().timeline_expanded = true;
  window.workspace().timeline_height = 460; window.apply_layout(); window.raise(); window.activateWindow();
  editor.session.select(owner, SelectionGesture::replace);
  for (auto* widget : window.findChildren<QWidget*>())
    if (auto* timeline = dynamic_cast<TimelinePanel*>(widget)) timeline->setNodeGraph(ref);
  auto* panel = dynamic_cast<NodeGraphPanel*>(window.findChild<QWidget*>("nodeGraphPanel"));
  if (!panel) { fail("panel"); return; }
  panel->setGraph(ref); window.sync_panels({});
  auto* canvas = dynamic_cast<NodeGraphCanvas*>(panel->findChild<QWidget*>("nodeGraphCanvas"));
  auto* card = canvas ? canvas->nodeWidget(writer.id) : nullptr;
  if (!card || !qFuzzyCompare(window.devicePixelRatioF(), 1.5)) { fail("proxy/DPR fixture"); return; }
  auto* section = dynamic_cast<CollapsibleAttributeSection*>(card->findChild<QWidget*>("nodeGraphGroup.Transform"));
  if (!section || !section->expanded()) { fail("expanded Transform group"); return; }
  const auto wait = [](int ms = 40) { QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec(); };
  wait(); canvas->resetTransform();
  canvas->centerOn(card->sceneBodyRect().center().x(), card->sceneBodyRect().top() + canvas->viewport()->height() / 2. - 40.);
  wait();
  const auto pointer = [&](QPoint local) {
    const auto point = canvas->viewport()->mapTo(&window, local); const auto dpr = window.devicePixelRatioF();
    return QProcess::execute("xdotool", {"mousemove", "--window", QString::number(window.winId()),
        QString::number(qRound(point.x() * dpr)), QString::number(qRound(point.y() * dpr))}) == 0;
  };
  const auto snapshot = [&](const char* name) {
    const auto image = externally_composed_native_widget(window);
    if (image.isNull() || !image.save(output + "/" + name + ".png")) return QImage{};
    const auto at = canvas->viewport()->mapTo(&window, QPoint{}); const auto dpr = window.devicePixelRatioF();
    auto crop = image.copy(QRect(qRound(at.x()*dpr), qRound(at.y()*dpr),
        qRound(canvas->viewport()->width()*dpr), qRound(canvas->viewport()->height()*dpr)));
    crop.save(output + "/" + name + "-viewport.png"); return crop;
  };
  const QPoint start(canvas->viewport()->width() - 40, canvas->viewport()->height() - 30);
  if (!pointer(start)) { fail("pointer"); return; } wait();
  if (snapshot("before").isNull() || QProcess::execute("xdotool", {"mousedown", "2"}) != 0) { fail("press/capture"); return; }
  QJsonArray pan_costs;
  for (int step = 1; step <= 40; ++step) {
    QElapsedTimer timer; timer.start();
    if (!pointer(start - QPoint(0, step * 3))) { fail("middle drag"); return; }
    QApplication::processEvents(); QApplication::processEvents();
    pan_costs.append(timer.nsecsElapsed() / 1e6); wait(20);
  }
  if (QProcess::execute("xdotool", {"mouseup", "2"}) != 0) { fail("release"); return; } wait();
  const auto after = snapshot("after-pan");
  auto* proxy = card->graphicsProxyWidget();
  const auto device_rect = canvas->viewportTransform().mapRect(proxy->sceneBoundingRect());
  if (device_rect.top() >= 0 || device_rect.height() <= canvas->viewport()->height() * 1.2) { fail("top-edge partial cache fixture"); return; }
  proxy->setCacheMode(QGraphicsItem::NoCache); proxy->setCacheMode(QGraphicsItem::DeviceCoordinateCache);
  canvas->viewport()->update(); wait();
  const auto fresh = snapshot("fresh-cache");
  if (after.isNull() || fresh.isNull() || after.size() != fresh.size()) { fail("comparison images"); return; }
  int changed = 0; for (int y = 0; y < after.height(); ++y) for (int x = 0; x < after.width(); ++x)
    changed += after.pixel(x, y) != fresh.pixel(x, y);
  QFile report(output + "/pan.json"); if (!report.open(QIODevice::WriteOnly)) { fail("report"); return; }
  report.write(QJsonDocument(QJsonObject{{"pid", QCoreApplication::applicationPid()}, {"dpr", window.devicePixelRatioF()},
      {"changed_pixels", changed}, {"card_top", device_rect.top()}, {"card_height", device_rect.height()},
      {"viewport_height", canvas->viewport()->height()}, {"pointer_and_event_pump_ms", pan_costs}}).toJson());
  QApplication::exit(0);
}
}

void run_node_graph_card_visual(DesktopHarnessWindow& window, const QString& output) {
  using namespace vecto::core;
  using namespace vecto::ui::windows;
  const auto fail = [](const char* text) { std::fprintf(stderr, "Node card visual: %s\n", text); QApplication::exit(1); };
  if (qEnvironmentVariable("DISPLAY") != ":5" || QGuiApplication::platformName() != "xcb") {
    fail("capture requires the isolated Xephyr :5 display"); return;
  }
  if (!QDir().mkpath(output)) { fail("output directory"); return; }
  if (QApplication::arguments().contains("--node-graph-proxy-pan")) { proxy_pan_visual(window, output); return; }
  auto& editor = window.editor();
  if (!editor.creation.create_rectangle().ok || !editor.node_graphs.add_node_graphs().ok) { fail("owner"); return; }
  const auto owner = *editor.session.selection().primary;
  auto graph = editor.session.document().object_of(owner)->node_graphs.front();
  const NodeGraphRef ref{owner, graph.id};
  const auto make = [](std::string_view type, Point at) {
    PropertyGraphNode node; node.id = make_uuid_v7(); node.position = at;
    if (!configure_graph_native(node, type)) std::abort();
    node.name = std::string(graph_native_type(node)->label);
    return node;
  };
  auto a = make("rectangle", {0, 0}), b = make("rectangle", {0, 400});
  auto transform = make("modifier.generate.transform", {300, 0}); transform.inputs[0] = b.id;
  auto boolean = make("boolean_geometry", {600, 0}); boolean.inputs[0] = a.id; boolean.inputs[1] = transform.id;
  auto trim = make("trim_curve", {900, 0}); trim.inputs[0] = boolean.id;
  auto blend = make("blend_geometry", {1200, 0}); blend.inputs[0] = trim.id; blend.inputs[1] = a.id;
  PropertyGraphNode sink; sink.id = make_uuid_v7(); sink.kind = PropertyGraphNodeKind::output_geometry;
  sink.position = {1500, 0}; sink.inputs[0] = blend.id;
  graph.nodes = {a, b, transform, boolean, trim, blend, sink};
  std::vector<CardVisualTarget> targets{{transform.id, std::string(kTransformPositionX), "transform-keyed"},
      {boolean.id, std::string(kBooleanMode), "boolean-dropdown"},
      {trim.id, "@profiles", "trim-profile"}, {blend.id, "@profiles", "blend-profile"}};
  const bool zoom_capture = QApplication::arguments().contains("--node-graph-card-zooms");
  const bool reference_capture = QApplication::arguments().contains("--node-graph-card-references");
  const bool noise_capture = QApplication::arguments().contains("--node-graph-card-noise");
  const bool field_capture = QApplication::arguments().contains("--node-graph-card-field");
  const bool socket_capture = reference_capture || noise_capture || field_capture || QApplication::arguments().contains("--node-graph-card-sockets");
  if (zoom_capture) { targets.pop_back(); append_zoom_targets(graph, targets); }
  if (QApplication::arguments().contains("--node-graph-card-families")) {
    targets.clear(); append_card_family_targets(graph, targets);
  }
  if (QApplication::arguments().contains("--node-graph-card-checkboxes")) {
    targets.clear(); append_checkbox_targets(graph, targets);
  }
  if (!editor.node_graphs.replace_node_graph(ref, graph).ok) { fail("graph"); return; }
  if (socket_capture) { targets.clear(); if (!(field_capture ? append_field_card_targets(editor, ref, targets) : noise_capture ? append_noise_card_targets(editor, ref, targets) : reference_capture ?
      append_reference_card_targets(editor, ref, targets) : append_socket_card_targets(editor, ref, targets))) { fail("socket family fixture"); return; } }
  auto document = editor.session.document();
  const auto property = graph_parameter_property(graph.id, transform.id, kTransformPositionX);
  if (!document.upsert_animation_key(owner, property, 0, 30., AnimationInterpolation::linear) ||
      !document.upsert_animation_key(owner, property, 10, 60., AnimationInterpolation::linear)) { fail("keys"); return; }
  if (zoom_capture || QApplication::arguments().contains("--node-graph-card-families") || QApplication::arguments().contains("--node-graph-card-checkboxes")) for (const auto& target : targets) {
    if (target.field.empty() || target.field == "@profiles") continue;
    const auto address = target.field == "number" ? graph_number_property(graph.id, target.node) :
        graph_parameter_property(graph.id, target.node, target.field);
    const auto value = animation_base_value(document, owner, address);
    if (!value || !document.upsert_animation_key(owner, address, 0, *value, AnimationInterpolation::step)) { fail("family field key"); return; }
    if (target.peer) {
      const auto peer_address = graph_parameter_property(graph.id, *target.peer, target.field);
      const auto peer_value = animation_base_value(document, owner, peer_address);
      if (!peer_value || !document.upsert_animation_key(owner, peer_address, 0, *peer_value, AnimationInterpolation::step)) { fail("mixed field key"); return; }
    }
  }
  const auto path = std::filesystem::path((output + "/fixture.vecto").toStdU16String());
  if (!DocumentCodec::write_atomic(path, document).ok || !editor.session.open(path).ok) { fail("fixture save/open"); return; }
  window.resize(zoom_capture || socket_capture ? 1600 : 1500, zoom_capture || socket_capture ? 940 : 860); window.move(10, 10);
  window.workspace().animation_mode = true; window.workspace().timeline_expanded = true;
  window.workspace().timeline_height = zoom_capture || socket_capture ? 780 : 600; window.apply_layout(); window.raise(); window.activateWindow();
  editor.session.select(owner, SelectionGesture::replace);
  for (auto* widget : window.findChildren<QWidget*>())
    if (auto* timeline = dynamic_cast<TimelinePanel*>(widget)) timeline->setNodeGraph(ref);
  auto* panel = dynamic_cast<NodeGraphPanel*>(window.findChild<QWidget*>("nodeGraphPanel"));
  if (!panel) { fail("production node graph panel"); return; }
  panel->setGraph(ref); window.sync_panels({});
  auto* canvas = dynamic_cast<NodeGraphCanvas*>(panel->findChild<QWidget*>("nodeGraphCanvas"));
  if (!canvas) { fail("production node graph canvas"); return; }
  const auto wait = [&] {
    QEventLoop loop; QTimer::singleShot(180, &loop, &QEventLoop::quit); loop.exec();
    // Keep the complete 2.5x profile inside the real app window on the fixed Xephyr screen.
    // This capture-only framing uses the production dock layout; workspace limits stay unchanged.
    if (zoom_capture || socket_capture) if (auto* dock = dynamic_cast<vecto_desktop::TimelineDock*>(window.findChild<QWidget*>("timeline"))) {
      dock->apply_layout(QRect(4, 44, window.width() - 8, window.height() - 48), false); dock->raise();
    }
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  };
  const auto pointer = [&](QPoint position) {
    const auto scale = window.devicePixelRatioF();
    return QProcess::execute("xdotool", {"mousemove", "--window", QString::number(window.winId()),
        QString::number(qRound(position.x()*scale)), QString::number(qRound(position.y()*scale))}) == 0;
  };
  QJsonArray captures, cache_checks, handoffs;
  double graph_zoom = 1.;
  QRect target_rect;
  const auto rect_json = [](QRect r) { return QJsonArray{r.x(), r.y(), r.width(), r.height()}; };
  const auto geometry = [&](QWidget* root) {
    QJsonObject result;
    auto* number = dynamic_cast<vecto::ui::ScrubbableDoubleSpinBox*>(root);
    if (!number && root) number = dynamic_cast<vecto::ui::ScrubbableDoubleSpinBox*>(root->findChild<QDoubleSpinBox*>());
    if (number) {
      auto* line = static_cast<vecto::ui::NumericLineEdit*>(number->findChild<QLineEdit*>());
      result.insert("number", QJsonObject{{"rect", rect_json(number->rect())}, {"line", rect_json(line->geometry())},
          {"content", rect_json(line->textContentsRect())}, {"text", line->text()}, {"font", line->font().toString()}});
    }
    if (auto* tabs = qobject_cast<QTabWidget*>(root)) {
      auto* page = tabs->currentWidget(); auto* layout = page->layout();
      result.insert("profile", QJsonObject{{"rect", rect_json(tabs->rect())}, {"page", rect_json(page->geometry())},
          {"caption", rect_json(layout->itemAt(0)->geometry())}, {"curve", rect_json(layout->itemAt(1)->geometry())}});
    }
    return result;
  };
  const auto capture = [&](const QString& name, const QString& state) {
    wait();
    // Dismiss only this application's transient help, without moving the pointer or editor focus.
    for (auto* widget : QApplication::topLevelWidgets()) if (widget->windowType() == Qt::ToolTip) widget->hide();
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const auto image = externally_composed_native_widget(window);
    if (image.isNull() || !image.save(output + "/" + name + ".png")) return false;
    const auto dpr = window.devicePixelRatioF();
    const auto field = target_rect.adjusted(-6, -6, 6, 6);
    if (!image.copy(QRect(qRound(field.x()*dpr), qRound(field.y()*dpr), qRound(field.width()*dpr), qRound(field.height()*dpr)))
        .save(output + "/" + name + "-field.png")) return false;
    QJsonArray probes;
    probes.append(geometry(canvas->findChild<QWidget*>("nodeGraphNumericStyleProbe")));
    for (auto* tabs : canvas->findChildren<QTabWidget*>()) probes.append(geometry(tabs));
    captures.append(QJsonObject{{"file", name + ".png"}, {"state", state},
        {"live_geometry", geometry(canvas->nativeEditor()->control())}, {"probe_geometry", probes},
        {"window_id", QString::number(window.winId())}, {"width", image.width()}, {"height", image.height()},
        {"dpr", window.devicePixelRatioF()}, {"graph_zoom", graph_zoom},
        {"field_rect", QJsonArray{target_rect.x(), target_rect.y(), target_rect.width(), target_rect.height()}}});
    return true;
  };
  for (const auto theme : {UiTheme::Dark, UiTheme::Light, UiTheme::Custom}) {
    const QString theme_name = theme == UiTheme::Dark ? "dark" : theme == UiTheme::Light ? "light" : "custom";
    if (theme == UiTheme::Custom) {
      auto palette = builtin_theme_palette(UiTheme::Light);
      palette.colors[static_cast<std::size_t>(ThemeColorRole::Surface)] = QColor("#ead4bd");
      set_theme_preview(window, theme, palette);
    } else set_ui_theme(theme);
    const std::vector<double> zooms = socket_capture && theme == UiTheme::Dark ? std::vector<double>{1., 2.5} :
        zoom_capture && theme != UiTheme::Custom ? std::vector<double>{.25, .8, 1., 2.5} : std::vector<double>{1.};
    for (const double zoom : zooms) {
    graph_zoom = zoom;
    const auto group_name = theme_name + (zoom_capture || socket_capture ? "-zoom-" + QString::number(zoom) : QString{});
    for (const auto& target : targets) {
      pointer({20, 70}); canvas->nativeEditor()->clear();
      if (socket_capture) { auto context = ref; context.path = target.path; panel->setGraph(context); }
      canvas->selectNode(target.node); panel->refresh();
      if (target.peer) { canvas->selectNodes({target.node, *target.peer}); panel->refresh(); }
      if (zoom_capture || socket_capture) wait();
      auto* card = canvas->nodeCard(target.node);
      if (noise_capture && card->painted) {
        // The Mapping group holds Offset, Scale X/Y and Rotation.
        auto view = card->painted->propertyView(); view.expanded["Mapping"] = true;
        card->painted->setPropertyView(view); wait();
      }
      if (target.field.empty()) canvas->selectNodes({});
      auto row = target.field.empty() ? card->painted->boundingRect() :
          target.field == "@profiles" ? card->painted->profileRect() : card->painted->row(target.field)->rect;
      if (reference_capture && target.field == "@outputs") row.setHeight(std::min(row.height(), 180.));
      // Control-free socket cards use a named output row, just as editable cards
      // use a default row. Tall schemas must retain the requested zoom.
      if (socket_capture && target.field.empty()) for (const auto& socket : card->outputSockets()) {
        if (const auto point = card->outputPosition(socket)) {
          row = QRectF(16, card->painted->mapFromScene(*point).y() - 15, card->painted->boundingRect().width() - 24, 30);
          break;
        }
      }
      struct CacheBefore { NodeGraphPaintedCard* card; std::uint64_t redraws; };
      std::vector<CacheBefore> before;
      if (zoom_capture) for (auto* item : canvas->scene()->items())
        if (auto* painted = dynamic_cast<NodeGraphPaintedCard*>(item)) before.push_back({painted, painted->observations.full_redraws});
      canvas->setTransform(QTransform::fromScale(zoom, zoom)); canvas->centerOn(card->painted->mapToScene(row.center())); wait();
      if (zoom_capture) {
        const auto visible = canvas->mapToScene(canvas->viewport()->rect()).boundingRect();
        QJsonArray visible_cards;
        std::vector<std::pair<NodeGraphPaintedCard*, std::uint64_t>> warmed;
        for (const auto& entry : before) if (entry.card->sceneBoundingRect().intersects(visible)) {
          const auto count = entry.card->observations.full_redraws - entry.redraws;
          if (count > 1) { fail("repeated full cache rasterization within zoom step"); return; }
          visible_cards.append(QJsonObject{{"node", QString::fromStdString(entry.card->node().id.text())}, {"full_redraws", double(count)}});
          warmed.emplace_back(entry.card, entry.card->observations.cache_updates);
        }
        for (int repaint = 0; repaint != 2; ++repaint) { canvas->viewport()->update(); wait(); }
        for (const auto& [painted, updates] : warmed)
          if (painted->observations.cache_updates != updates) { fail("unchanged zoom repaints rasterized cache again"); return; }
        const auto size = (card->painted->boundingRect().size() * zoom * window.devicePixelRatioF()).toSize();
        cache_checks.append(QJsonObject{{"target", QString::fromStdString(target.name)}, {"theme", theme_name}, {"zoom", zoom},
            {"visible_cards", visible_cards}, {"stable_repaints", 2}, {"target_raster_bytes", double(size.width()) * size.height() * 4},
            {"target_direct_draw", double(size.width()) * size.height() * 4 > 4 * 1024 * 1024}});
      }
      const auto viewport_rect = canvas->mapFromScene(card->painted->mapRectToScene(row)).boundingRect();
      if ((zoom_capture || socket_capture) && !canvas->viewport()->rect().contains(viewport_rect)) { fail("complete zoom field visible in app window"); return; }
      target_rect = QRect(canvas->viewport()->mapTo(&window, viewport_rect.topLeft()), viewport_rect.size());
      const auto name = group_name + "-" + QString::fromStdString(target.name);
      if (!capture(name + "-idle", "painted; no live editor")) { fail("idle capture"); return; }
      const auto local = canvas->viewport()->mapTo(&window, canvas->mapFromScene(card->painted->mapToScene(row.center())));
      if (!pointer(local)) { fail("X11 pointer driver"); return; } wait();
      if (target.field.empty()) {
        if (QProcess::execute("xdotool", {"click", "1"}) != 0) { fail("control-free selection"); return; }
        wait(); canvas->centerOn(card->painted->mapToScene(row.center())); wait();
        const auto selected_rect = canvas->mapFromScene(card->painted->mapRectToScene(row)).boundingRect();
        target_rect = QRect(canvas->viewport()->mapTo(&window, selected_rect.topLeft()), selected_rect.size());
        if (!capture(name + "-selected", "selected control-free painted card")) {
          fail("control-free card selection capture"); return;
        }
        continue;
      }
      if (!canvas->nativeEditor()->control() || canvas->nativeEditor()->property() != target.field) { fail("native hover handoff"); return; }
      if (zoom_capture && canvas->nativeEditor()->row() && canvas->nativeEditor()->row()->number()) {
        const auto address = target.field == "number" ? graph_number_property(graph.id, target.node) : graph_parameter_property(graph.id, target.node, target.field);
        const auto options = field_target_options(editor.session.displayed_document(), owner);
        auto* badge = canvas->nativeEditor()->control()->findChild<QWidget*>("attributeFieldButton");
        if (std::ranges::find(options, address, &ModifierTargetOption::property) != options.end() || (badge && badge->isVisible())) {
          fail("unexpected Field badge eligibility in graph-parameter fixture"); return;
        }
      }
      if (!capture(name + "-engaged", "real shared editor after X11 hover")) { fail("engaged capture"); return; }
      if (zoom_capture && (zoom == .25 || zoom == 2.5) && canvas->nativeEditor()->row() && canvas->nativeEditor()->row()->number()) {
        const auto address = target.field == "number" ? graph_number_property(graph.id, target.node) : graph_parameter_property(graph.id, target.node, target.field);
        const auto initial = animation_base_value(editor.session.displayed_document(), owner, address);
        const auto undo = editor.session.undo_size();
        // At minimum zoom the label's left edge overlaps the socket's screen-space hit area.
        const auto start = canvas->viewport()->mapTo(&window, canvas->mapFromScene(card->painted->mapToScene(row.center())));
        pointer(start);
        if (QProcess::execute("xdotool", {"mousedown", "1"}) != 0) { fail("X11 scrub press"); return; } wait();
        pointer(start + QPoint(24, 0)); wait();
        if (QProcess::execute("xdotool", {"mouseup", "1"}) != 0) { fail("X11 scrub release"); return; } wait();
        if (animation_base_value(editor.session.displayed_document(), owner, address) == initial ||
             editor.session.undo_size() != undo + 1 || editor.session.transaction_active()) {
          std::fprintf(stderr, "Scrub target=%s zoom=%.2f changed=%d undo_delta=%lld active=%d\n", target.name.c_str(), zoom,
              animation_base_value(editor.session.displayed_document(), owner, address) != initial,
              static_cast<long long>(editor.session.undo_size()) - static_cast<long long>(undo), editor.session.transaction_active());
          fail("first X11 scrub gesture/undo at zoom extreme"); return;
        }
        if (!editor.session.undo().ok) { fail("restore scrub evidence value"); return; } panel->refresh(); wait();
        QPoint leave;
        bool blank = false;
        for (const auto point : {QPoint(8, 8), QPoint(8, canvas->viewport()->height()-8), QPoint(canvas->viewport()->width()-8, 8)})
          if (canvas->scene()->items(canvas->mapToScene(point)).empty()) { leave = canvas->viewport()->mapTo(&window, point); blank = true; break; }
        if (!blank || !pointer(leave)) { fail("blank graph focus target"); return; }
        if (QProcess::execute("xdotool", {"click", "1"}) != 0) { fail("release editor focus"); return; } wait();
        if (canvas->nativeEditor()->control()) { fail("editor did not return to painted row after gesture/focus ended"); return; }
        handoffs.append(QJsonObject{{"target", QString::fromStdString(target.name)}, {"theme", theme_name}, {"zoom", zoom},
            {"first_scrub_changed_value", true}, {"undo_steps", 1}, {"released_to_painted", true}});
        if (!capture(name + "-released", "painted after real X11 scrub, release, undo and focus leave")) { fail("released capture"); return; }
      }
      if (target.node == boolean.id || qobject_cast<QComboBox*>(canvas->nativeEditor()->row() ? canvas->nativeEditor()->row()->field() : nullptr)) {
        auto* combo = qobject_cast<QComboBox*>(canvas->nativeEditor()->row()->field());
        const auto at = combo->mapTo(canvas->nativeEditor()->control(), QPoint{combo->width()-12, combo->height()/2});
        const auto scene = canvas->nativeEditor()->control()->graphicsProxyWidget()->mapToScene(at);
        pointer(canvas->viewport()->mapTo(&window, canvas->mapFromScene(scene)));
        if (QProcess::execute("xdotool", {"click", "1"}) != 0) { fail("dropdown click"); return; }
        if (!capture(name + "-open", "real dropdown popup after X11 click")) { fail("dropdown capture"); return; }
        QProcess::execute("xdotool", {"key", "Escape"}); wait();
      }
    }
    if (!save_family_comparisons(output, group_name, targets)) { fail("window-crop comparison sheets"); return; }
    }
  }
  QFile manifest(output + "/captures.json");
  if (!manifest.open(QIODevice::WriteOnly)) { fail("capture manifest"); return; }
  manifest.write(QJsonDocument(QJsonObject{{"pid", double(QCoreApplication::applicationPid())},
      {"display", ":5"}, {"capture", "X11 window-only QScreen::grabWindow / XGetImage"}, {"captures", captures},
      {"cache_checks", cache_checks}, {"pointer_handoffs", handoffs},
      {"field_badge_note", "Graph parameter addresses are not Field-target options; these controls correctly have no Field-binding badge."}}).toJson());
  QApplication::exit(0);
}
}
