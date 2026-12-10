// The Node Graph editor on an FX Graph (docs/features/fx-graph.md): owner = the Style
// definition, tag = the FX Graph effect. Its Add menu lists the FX kinds a node can hold and
// the value nodes, selecting a filter node shows that FX's card in the inspector, and a value
// wire dropped on a node drives (or, from "+ Control", exposes) one of its parameters.
#include "node_graph_panel.hpp"

#include "attribute_tooltips.hpp"
#include "effect_menu.hpp"
#include "node_graph_painted_card.hpp"
#include "node_graph_port_types.hpp"
#include "node_graph_socket_rows.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_graph_groups.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>

#include <algorithm>
#include <tuple>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

bool NodeGraphPanel::fxGraph() const {
  return current_ && editor_.session.document().appearance.find_style_definition(current_->owner) &&
      core::node_graph(editor_.session.document(), *current_);
}

std::optional<core::Uuid> NodeGraphPanel::fxPreviewOwner() const {
  const auto owners = editor_.session.document().appearance.style_owners(current_->owner);
  if (const auto& primary = editor_.session.selection().primary; primary && std::ranges::find(owners, *primary) != owners.end())
    return *primary;
  if (!owners.empty()) return owners.front();
  return std::nullopt;
}

void NodeGraphPanel::previewFxNode(const core::Uuid& id) {
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  const auto* node = graph ? core::graph_node(*graph, id) : nullptr;
  const auto owner = fxPreviewOwner();
  if (!node || !owner || !fxStagePreviewRequested) return;
  // A filter or Merge previews its own result (only the nodes reaching it run); Output
  // previews the graph's result. The Input node has nothing of its own to show.
  core::Uuid stage;
  if (core::fx_graph_member_node(node->kind)) stage = node->id;
  else if (node->kind == core::PropertyGraphNodeKind::fx_output) stage = current_->tag;
  else return;
  fxStagePreviewRequested(core::FxBranchSource{{}, *owner, current_->owner, stage});
}

void NodeGraphPanel::selectFxGraphMember() {
  if (!fxGraph() || canvas_->selectedNodes().size() != 1) return;
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  const auto* node = graph ? core::graph_node(*graph, canvas_->selectedNodes().front()) : nullptr;
  // A Repeat Begin shows its zone's settings, which its Repeat End holds.
  if (node && node->kind == core::PropertyGraphNodeKind::fx_repeat_begin) node = core::fx_graph_repeat_partner(*graph, *node);
  if (!node || !core::fx_graph_member_node(node->kind)) return;
  const auto result = editor_.session.select_effect(core::EffectSelection{current_->owner, node->id});
  if (!result.ok) failed_(QString::fromStdString(result.message));
}

void NodeGraphPanel::showFxAddMenu(std::optional<GraphSocket> input, std::optional<GraphOutput> output,
                                   std::optional<QPoint> screen, std::optional<core::Point> position) {
  const auto ref = *current_;
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("nodeGraphFxAddMenu"));
  menu.setToolTipsVisible(true);
  menu.setStyleSheet(QStringLiteral("QMenu { menu-scrollable: 1; }"));
  auto* search_action = new QWidgetAction(&menu);
  auto* search = new QLineEdit(&menu);
  search->setObjectName(QStringLiteral("nodeGraphFxSearch"));
  search->setPlaceholderText(QStringLiteral("Search FX…"));
  search->setAccessibleName(QStringLiteral("Search FX Graph nodes"));
  search->setToolTip(attribute_tooltip(QStringLiteral("FxGraphNodeSearch")));
  search_action->setDefaultWidget(search);
  menu.addAction(search_action);
  std::optional<core::EffectType> chosen;
  // Graph-only nodes: Merge, Switch and a Repeat zone (docs/features/fx-graph.md, section 17).
  std::vector<QAction*> graph_only;
  for (const auto& [type, name, id, help] : {
           std::tuple{core::EffectType::merge, "Merge", "nodeGraphAddMerge", "FxGraphAddMerge"},
           std::tuple{core::EffectType::fx_switch, "Switch", "nodeGraphAddSwitch", "FxGraphAddSwitch"},
           std::tuple{core::EffectType::fx_repeat, "Repeat", "nodeGraphAddRepeat", "FxGraphAddRepeat"},
           std::tuple{core::EffectType::combine_channels, "Combine Channels", "nodeGraphAddCombineChannels",
                      "NodeGraphCombineChannels"}}) {
    auto* action = menu.addAction(QString::fromUtf8(name));
    action->setObjectName(QString::fromUtf8(id));
    action->setData(static_cast<int>(type));
    action->setToolTip(attribute_tooltip(QString::fromUtf8(help)));
    connect(action, &QAction::triggered, &menu, [&chosen, kind = type] { chosen = kind; });
    graph_only.push_back(action);
  }
  menu.addSeparator();
  populate_effect_menu(&menu, [&chosen](core::EffectType type) { chosen = type; }, QStringLiteral("FxGraph"),
                       QStringLiteral("FxGraph"), {}, [](core::EffectType type) { return core::fx_graph_node_effect(type); });
  // Value nodes (docs/features/fx-graph.md, section 15): one entry per family, by category;
  // the node's card switches its mode.
  menu.addSeparator();
  auto* values = menu.addMenu(QStringLiteral("Values"));
  values->setObjectName(QStringLiteral("nodeGraphFxValues"));
  values->setToolTipsVisible(true);
  values->menuAction()->setToolTip(attribute_action_tooltip(QStringLiteral("FxGraphValueNodes")));
  std::optional<core::PropertyGraphNodeKind> value_kind;
  std::vector<QAction*> value_actions;
  {
    std::vector<std::pair<std::string_view, QMenu*>> value_categories;
    for (const auto category : {"Input", "Math", "Logic", "Properties", "Vector", "Color", "Noise", "Fields", "String"})
      value_categories.emplace_back(category, nullptr);
    std::vector<core::PropertyGraphNodeKind> families;
    for (const auto& type : core::kGraphNodeTypes) {
      if (!core::fx_graph_value_node(type.kind) || type.kind == core::PropertyGraphNodeKind::group_value) continue;
      const auto family = core::graph_node_family(type.kind);
      if (std::ranges::find(families, family) != families.end()) continue;
      families.push_back(family);
      const auto at = std::ranges::find(value_categories, core::graph_node_category(type.kind),
                                        &std::pair<std::string_view, QMenu*>::first);
      if (at == value_categories.end()) continue;
      if (!at->second) {
        at->second = new QMenu(QString::fromUtf8(at->first.data(), static_cast<qsizetype>(at->first.size())), values);
        at->second->setToolTipsVisible(true);
      }
      auto* action = at->second->addAction(QString::fromUtf8(core::graph_family_label(type.kind).data()));
      action->setObjectName(QStringLiteral("nodeGraphFxValue_") + QString::fromUtf8(type.id.data()));
      action->setData(static_cast<int>(type.kind));
      action->setToolTip(attribute_action_tooltip(QStringLiteral("FxGraphValueNodes")));
      connect(action, &QAction::triggered, &menu, [&value_kind, kind = type.kind] { value_kind = kind; });
      value_actions.push_back(action);
    }
    for (const auto& [name, category] : value_categories)
      if (category) values->addMenu(category);
  }
  // Search lists every matching kind flat, in catalog order.
  std::vector<QMenu*> categories;
  std::vector<QAction*> results;
  for (auto* action : menu.actions()) {
    auto* category = action->menu();
    if (!category) continue;
    categories.push_back(category);
    for (auto* entry : category->actions()) {
      if (entry->isSeparator() || !entry->data().isValid()) continue;
      auto* result = new QAction(entry->text(), &menu);
      result->setData(entry->data());
      result->setToolTip(entry->toolTip());
      result->setVisible(false);
      connect(result, &QAction::triggered, &menu, [&chosen, type = entry->data().toInt()] {
        chosen = static_cast<core::EffectType>(type);
      });
      results.push_back(result);
    }
  }
  for (auto* entry : value_actions) {
    auto* result = new QAction(entry->text(), &menu);
    result->setToolTip(entry->toolTip());
    result->setVisible(false);
    connect(result, &QAction::triggered, &menu, [&value_kind, kind = entry->data().toInt()] {
      value_kind = static_cast<core::PropertyGraphNodeKind>(kind);
    });
    results.push_back(result);
  }
  for (auto* result : results) menu.addAction(result);
  connect(search, &QLineEdit::textChanged, &menu, [categories, results, graph_only, values](const QString& text) {
    const auto terms = text.simplified().split(' ', Qt::SkipEmptyParts);
    for (auto* category : categories) category->menuAction()->setVisible(terms.isEmpty());
    values->menuAction()->setVisible(terms.isEmpty());
    const auto matches = [&](const QAction* action) {
      return std::ranges::all_of(terms, [&](const auto& term) { return action->text().contains(term, Qt::CaseInsensitive); });
    };
    for (auto* action : graph_only) action->setVisible(matches(action));
    for (auto* result : results) result->setVisible(!terms.isEmpty() && matches(result));
  });
  connect(search, &QLineEdit::returnPressed, &menu, [&menu, results, graph_only] {
    for (auto* action : graph_only)
      if (action->isVisible()) { action->trigger(); menu.close(); return; }
    for (auto* result : results)
      if (result->isVisible()) { result->trigger(); menu.close(); return; }
  });
  search->setFocus();
  menu.exec(screen.value_or(create_->mapToGlobal(QPoint{0, create_->height()})));
  if (value_kind && current_ == ref) {
    addFxValueNode(*value_kind, input, output, position);
    return;
  }
  if (!chosen || current_ != ref) return;
  finishNumeric();
  const auto at = position.value_or(canvas_->insertionPosition());
  // Inside a node group the node joins it; a wire from a group socket reads the flat
  // output behind it, and one dragged from a group's input side is not kept.
  const auto* flat = core::node_graph(editor_.session.document(), ref);
  output = fxFlatOutput(output);
  if (input && flat && core::fx_group_view_node(*flat, input->node)) input.reset();
  auto result = editor_.effects.add_fx_graph_node(ref.owner, ref.tag, *chosen, at, ref.path);
  if (!result.ok) { finish(result); return; }
  // The new node's id is its member's id, which add_fx_graph_node selected.
  const auto& selected = editor_.session.selected_effect();
  const auto created = selected ? selected->effect : core::Uuid{};
  // A dragged wire feeds a Repeat zone through its Begin.
  auto fed = created;
  if (*chosen == core::EffectType::fx_repeat)
    if (const auto* graph = core::node_graph(editor_.session.document(), ref))
      if (const auto* end = core::graph_node(*graph, created)) fed = end->loop_partner;
  if (!created.empty() && output)
    result = editor_.effects.connect_fx_graph(ref.owner, ref.tag, fed, 0, output->node, output->socket);
  else if (!created.empty() && input)
    result = editor_.effects.connect_fx_graph(ref.owner, ref.tag, input->node, input->port, created);
  finish(result);
  if (!created.empty()) canvas_->selectNode(created);
}

void NodeGraphPanel::addFxValueNode(core::PropertyGraphNodeKind kind, std::optional<GraphSocket> input,
                                    std::optional<GraphOutput> output, std::optional<core::Point> position) {
  finishNumeric();
  const auto node = core::make_fx_graph_value_node(kind, position.value_or(canvas_->insertionPosition()));
  // A wire from a value output feeds the new node's first input; a dragged input takes its output.
  const auto* source = output ? canvas_->nodeCard(output->node) : nullptr;
  const bool value_source = source && core::fx_graph_value_node(source->node().kind);
  const bool single_output = !core::graph_named_outputs(kind) && core::graph_node_type(kind)->has_output;
  // Only value inputs and parameter sockets take a value; image inputs keep their wires.
  const auto* target = input ? canvas_->nodeCard(input->node) : nullptr;
  const bool value_input = target && (core::fx_graph_value_node(target->node().kind) ||
                                      (core::fx_graph_member_node(target->node().kind) && input->port >= core::kFxGraphMaxInputs));
  edit([&](auto& graph) {
    graph.nodes.push_back(node);
    if (output && value_source && core::graph_input_count(node) > 0)
      applyConnections(graph, {{{node.id, 0}, *output}});
    else if (value_input && single_output) applyConnections(graph, {{*input, GraphOutput{node.id}}});
  });
  canvas_->selectNode(node.id);
}

namespace {
// The socket type a wire into FX parameter `type` must have.
QString parameter_type(core::AnimationValueType type) {
  using T = core::AnimationValueType;
  switch (type) {
    case T::integer: return QStringLiteral("Integer");
    case T::boolean: return QStringLiteral("Boolean");
    case T::color: return QStringLiteral("Color");
    case T::text: return QStringLiteral("String");
    default: return QStringLiteral("Number");
  }
}
}  // namespace

void NodeGraphPanel::showFxParameterMenu(const GraphOutput& source, const core::Uuid& id, QPoint screen) {
  // An FX Graph, or an object's own graph whose FX nodes keep their settings (MAT-012).
  const bool object_graph = !fxGraph() && objectGraph();
  if (!fxGraph() && !object_graph) return;
  const auto ref = *current_;
  const auto& document = editor_.session.document();
  const auto* effects = object_graph ? core::effect_list_of(document, ref.owner, id) : document.effects.effect_entries(ref.owner);
  if (!effects) return;
  const auto member = std::ranges::find(*effects, id, &core::EffectEntry::id);
  if (member == effects->end()) return;
  const bool expose = !object_graph && source.socket == core::kFxGraphNewControl;
  const auto* origin = canvas_->nodeCard(source.node);
  const auto type = origin ? origin->outputType(source.socket) : QString{};
  if (!expose && type == QStringLiteral("Image")) {
    failed_(QStringLiteral("Image wires go into image inputs. Drop a value wire on the node to drive a parameter."));
    return;
  }
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("nodeGraphFxParameterMenu"));
  menu.setToolTipsVisible(true);
  menu.setStyleSheet(QStringLiteral("QMenu { menu-scrollable: 1; }"));
  auto* search_action = new QWidgetAction(&menu);
  auto* search = new QLineEdit(&menu);
  search->setObjectName(QStringLiteral("nodeGraphFxParameterSearch"));
  search->setPlaceholderText(expose ? QStringLiteral("Expose parameter…") : QStringLiteral("Drive parameter…"));
  search->setAccessibleName(QStringLiteral("Search FX parameters"));
  search->setToolTip(attribute_tooltip(QStringLiteral("FxGraphParameterSearch")));
  search_action->setDefaultWidget(search);
  menu.addAction(search_action);
  const auto prefix = core::effect_animation_property(id, "");
  std::vector<QAction*> choices;
  for (const auto& property : core::graph_effect_properties(document, ref.owner, *member)) {
    const auto field = property.id.substr(prefix.size());
    if (!core::fx_graph_parameter_field(field)) continue;
    // A control takes a number, whole number, on/off, color or mode; a wire must match the type.
    const bool exposable = property.type != core::AnimationValueType::text ||
                           !core::effect_parameter_choices(member->type, field).empty();
    if (expose ? !exposable : !graph_port_accepts(parameter_type(property.type), type)) continue;
    auto* action = menu.addAction(QString::fromStdString(property.label));
    action->setData(QString::fromStdString(field));
    action->setToolTip(attribute_action_tooltip(QStringLiteral("effect.item.") + QString::fromStdString(field)));
    choices.push_back(action);
  }
  if (choices.empty()) {
    failed_(QStringLiteral("This FX has no parameter of the wire's type to drive."));
    return;
  }
  connect(search, &QLineEdit::textChanged, &menu, [choices](const QString& text) {
    const auto terms = text.simplified().split(' ', Qt::SkipEmptyParts);
    for (auto* action : choices)
      action->setVisible(std::ranges::all_of(terms, [&](const auto& term) { return action->text().contains(term, Qt::CaseInsensitive); }));
  });
  connect(search, &QLineEdit::returnPressed, &menu, [&menu, choices] {
    for (auto* action : choices)
      if (action->isVisible()) {
        menu.setActiveAction(action);
        action->trigger();
        menu.close();
        return;
      }
  });
  search->setFocus();
  QAction* chosen{};
  for (auto* action : choices) connect(action, &QAction::triggered, &menu, [&chosen, action] { chosen = action; });
  menu.exec(screen);
  if (!chosen || current_ != ref) return;
  finishNumeric();
  const auto field = chosen->data().toString().toStdString();
  if (object_graph) {
    std::string refusal;
    edit([&](core::NodeGraphTag& graph) { refusal = core::connect_fx_graph_parameter(graph, id, field, source.node, source.socket); });
    if (!refusal.empty()) failed_(QString::fromStdString(refusal));
  } else if (expose) finish(editor_.effects.expose_fx_graph_parameter(ref.owner, ref.tag, id, field, chosen->text().toStdString()));
  else if (const auto flat = fxFlatOutput(source))
    finish(editor_.effects.drive_fx_graph_parameter(ref.owner, ref.tag, id, field, flat->node, flat->socket));
}

std::string NodeGraphPanel::fxRowParameter(const GraphSocket& input) const {
  const auto* card = canvas_->nodeCard(input.node);
  if (!card || !card->painted || !card->painted->socketRows()) return {};
  const auto& rows = card->painted->socketRows();
  const auto found = std::ranges::find_if(rows->fx_rows, [&](const NodeGraphFxRow& row) {
    return !row.driven && row.port == input.port;
  });
  return found == rows->fx_rows.end() ? std::string{} : std::string(node_graph_fx_field(found->spec.id));
}

bool NodeGraphPanel::exposeFxConnections(const std::vector<GraphConnectionEdit>& edits) {
  if (!fxGraph()) return false;
  const auto found = std::ranges::find_if(edits, [](const GraphConnectionEdit& edit) {
    return edit.source && edit.source->socket == core::kFxGraphNewControl;
  });
  if (found == edits.end()) return false;
  const auto ref = *current_;
  const auto& document = editor_.session.document();
  const auto* graph = core::node_graph(document, ref);
  const auto* node = graph ? core::graph_node(*graph, found->input.node) : nullptr;
  // On a value node's input: a control of that input's type.
  if (node && core::fx_graph_value_node(node->kind)) {
    finishNumeric();
    finish(editor_.effects.expose_fx_graph_value_input(ref.owner, ref.tag, node->id, found->input.port));
    return true;
  }
  auto field = node ? std::string(core::fx_graph_parameter(*node, found->input.port)) : std::string{};
  if (field.empty() && node) field = fxRowParameter(found->input);
  if (field.empty()) {
    failed_(QStringLiteral("Drop + Control on an FX or Merge node, one of its parameter sockets, or a value node's input."));
    return true;
  }
  // The control takes the parameter's name, as its socket row shows it.
  std::string name;
  const auto* effects = document.effects.effect_entries(ref.owner);
  if (effects)
    if (const auto member = std::ranges::find(*effects, node->id, &core::EffectEntry::id); member != effects->end())
      for (const auto& property : core::graph_effect_properties(document, ref.owner, *member))
        if (property.id == core::effect_animation_property(node->id, field)) name = property.label;
  finishNumeric();
  finish(editor_.effects.expose_fx_graph_parameter(ref.owner, ref.tag, node->id, field, std::move(name)));
  return true;
}

}  // namespace vecto::ui::windows
