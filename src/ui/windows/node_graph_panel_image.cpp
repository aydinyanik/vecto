// Image nodes in an object's Node Graph (docs/features/procedural-materials.md, section 4):
// the Add menu's Image section (Object Image, Image Output, Merge, Switch, Repeat and every
// FX a graph node can hold) and selecting an FX node's settings in the inspector.
#include "node_graph_panel.hpp"

#include "attribute_tooltips.hpp"
#include "effect_menu.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QMenu>

#include <algorithm>
#include <tuple>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

namespace {

constexpr char kImageNodeProperty[] = "imageNode";
constexpr char kImageEffectProperty[] = "imageEffect";
constexpr char kSearchTermsProperty[] = "searchTerms";

}  // namespace

bool NodeGraphPanel::objectGraph() const {
  return current_ && !fxGraph() && current_->path.empty() && editor_.session.document().object_of(current_->owner) &&
         core::node_graph(editor_.session.document(), *current_);
}

bool NodeGraphPanel::groupGraph() const {
  return current_ && !fxGraph() && !current_->path.empty() && core::node_graph(editor_.session.document(), *current_);
}

std::optional<core::NodeGraphRef> NodeGraphPanel::memberGraph() const {
  if (objectGraph()) return *current_;
  if (groupGraph()) return core::graph_authored_ref(editor_.session.document(), *current_);
  return std::nullopt;
}

void NodeGraphPanel::addImageMenu(QMenu& menu, std::vector<QAction*>& choices, QAction*& triggered,
                                  std::vector<QMenu*>& categories, ImageMenuScope scope) {
  const bool in_group = groupGraph();
  if (!objectGraph() && !in_group) return;
  auto* images = menu.addMenu(QStringLiteral("Image"));
  images->setObjectName(QStringLiteral("nodeGraphCategory_Image"));
  images->setToolTipsVisible(true);
  images->menuAction()->setToolTip(attribute_action_tooltip(QStringLiteral("NodeGraphImageNodes")));
  categories.push_back(images);
  // A choice in the Image menu and its hidden twin among the search results.
  const auto add = [&](QMenu* parent, const QString& title, const char* property, int value, const QString& name,
                       const QString& help) {
    for (auto* target : {parent, &menu}) {
      auto* action = target->addAction(title);
      action->setObjectName(name);
      action->setProperty(property, value);
      action->setProperty(kSearchTermsProperty, title + QStringLiteral(" image"));
      action->setToolTip(attribute_tooltip(help));
      connect(action, &QAction::triggered, &menu, [&triggered, action] { triggered = action; });
      if (target == &menu) {
        action->setVisible(false);
        choices.push_back(action);
      }
    }
  };
  using K = core::PropertyGraphNodeKind;
  // A dragged Geometry wire: only the nodes of this menu that take geometry (Rasterize, Rasterize
  // Attribute and Set Appearance) or give it (Set Appearance). Inside a Node Group: the same
  // three, the member nodes a group may hold.
  if (in_group || scope != ImageMenuScope::all) {
    if (scope != ImageMenuScope::geometry_input)
      add(images, QStringLiteral("Rasterize"), kImageEffectProperty, static_cast<int>(core::EffectType::rasterize),
          QStringLiteral("nodeGraphCreate_rasterize"), QStringLiteral("NodeGraphRasterize"));
    add(images, QStringLiteral("Set Appearance"), kImageEffectProperty,
        static_cast<int>(core::EffectType::set_appearance), QStringLiteral("nodeGraphCreate_set_appearance"),
        QStringLiteral("NodeGraphSetAppearance"));
    if (scope != ImageMenuScope::geometry_input)
      add(images, QStringLiteral("Rasterize Attribute"), kImageEffectProperty,
          static_cast<int>(core::EffectType::rasterize_attribute), QStringLiteral("nodeGraphCreate_rasterize_attribute"),
          QStringLiteral("NodeGraphRasterizeAttribute"));
    return;
  }
  add(images, QStringLiteral("Object Image"), kImageEffectProperty, static_cast<int>(core::EffectType::object_image),
      QStringLiteral("nodeGraphCreate_object_image"), QStringLiteral("NodeGraphObjectImage"));
  add(images, QStringLiteral("Rasterize"), kImageEffectProperty, static_cast<int>(core::EffectType::rasterize),
      QStringLiteral("nodeGraphCreate_rasterize"), QStringLiteral("NodeGraphRasterize"));
  // A geometry node, beside Rasterize because both draw geometry with fills and strokes of their own.
  add(images, QStringLiteral("Set Appearance"), kImageEffectProperty,
      static_cast<int>(core::EffectType::set_appearance), QStringLiteral("nodeGraphCreate_set_appearance"),
      QStringLiteral("NodeGraphSetAppearance"));
  add(images, QStringLiteral("Rasterize Attribute"), kImageEffectProperty,
      static_cast<int>(core::EffectType::rasterize_attribute), QStringLiteral("nodeGraphCreate_rasterize_attribute"),
      QStringLiteral("NodeGraphRasterizeAttribute"));
  // Several named outputs (procedural-materials.md 5); the first one is Main.
  add(images, QStringLiteral("Image Output"), kImageNodeProperty, static_cast<int>(K::fx_output),
        QStringLiteral("nodeGraphCreate_image_output"), QStringLiteral("NodeGraphImageOutput"));
  images->addSeparator();
  for (const auto& [type, name, id, help] : {
           std::tuple{core::EffectType::merge, "Merge", "nodeGraphCreate_merge", "FxGraphAddMerge"},
           std::tuple{core::EffectType::fx_switch, "Switch", "nodeGraphCreate_switch", "FxGraphAddSwitch"},
           std::tuple{core::EffectType::fx_repeat, "Repeat", "nodeGraphCreate_repeat", "FxGraphAddRepeat"},
           std::tuple{core::EffectType::combine_channels, "Combine Channels", "nodeGraphCreate_combine_channels",
                      "NodeGraphCombineChannels"}})
    add(images, QString::fromUtf8(name), kImageEffectProperty, static_cast<int>(type), QString::fromUtf8(id),
        QString::fromUtf8(help));
  // Every FX kind a graph node can hold, by category, as in an FX Graph: a top-level
  // category of its own, so an FX is two choices away.
  auto* effects = menu.addMenu(QStringLiteral("FX"));
  effects->setObjectName(QStringLiteral("nodeGraphCategory_FX"));
  effects->setToolTipsVisible(true);
  effects->menuAction()->setToolTip(attribute_action_tooltip(QStringLiteral("NodeGraphImageFx")));
  categories.push_back(effects);
  populate_effect_menu(effects, [](core::EffectType) {}, QStringLiteral("FxGraph"), QStringLiteral("FxGraph"), {},
                       [](core::EffectType type) { return core::fx_graph_node_effect(type); });
  const auto tag = [&](QMenu* category, const auto& self) -> void {
    for (auto* entry : category->actions()) {
      if (auto* nested = entry->menu()) {
        self(nested, self);
        continue;
      }
      if (entry->isSeparator() || !entry->data().isValid()) continue;
      entry->setProperty(kImageEffectProperty, entry->data().toInt());
      entry->setData({});
      auto* result = menu.addAction(entry->text());
      result->setProperty(kImageEffectProperty, entry->property(kImageEffectProperty));
      result->setProperty(kSearchTermsProperty, entry->text() + QStringLiteral(" fx image"));
      result->setToolTip(entry->toolTip());
      result->setVisible(false);
      connect(entry, &QAction::triggered, &menu, [&triggered, entry] { triggered = entry; });
      connect(result, &QAction::triggered, &menu, [&triggered, result] { triggered = result; });
      choices.push_back(result);
    }
  };
  tag(effects, tag);
}

bool NodeGraphPanel::createImageNode(const QAction& chosen, std::optional<GraphSocket> input,
                                     std::optional<GraphOutput> output, core::Point position) {
  const auto node_kind = chosen.property(kImageNodeProperty);
  const auto effect_type = chosen.property(kImageEffectProperty);
  if (!node_kind.isValid() && !effect_type.isValid()) return false;
  const auto member_graph = memberGraph();
  if (!member_graph) return true;
  const auto ref = *current_;
  // The created node's image input reads a dragged output; a dragged image input reads it.
  const auto wire = [&](const core::Uuid& id, std::string_view output_name) {
    if (current_ != ref) return;
    if (output) {
      edit([&](auto& graph) { applyConnections(graph, {{{id, 0}, output}}); });
    } else if (input) {
      edit([&](auto& graph) { applyConnections(graph, {{*input, GraphOutput{id, std::string(output_name)}}}); });
    }
    canvas_->selectNode(id);
  };
  if (effect_type.isValid()) {
    const auto type = static_cast<core::EffectType>(effect_type.toInt());
    const auto result = editor_.effects.add_graph_fx_node(member_graph->owner, member_graph->tag, type, position);
    if (!result.ok) {
      failed_(QString::fromStdString(result.message));
      return true;
    }
    changed_();
    refresh();
    if (const auto selected = editor_.session.selected_effect()) wire(selected->effect, {});
    return true;
  }
  const auto* shown = core::node_graph(editor_.session.document(), *current_);
  if (!shown || static_cast<core::PropertyGraphNodeKind>(node_kind.toInt()) != core::PropertyGraphNodeKind::fx_output)
    return false;
  const auto node = core::make_image_output(*shown, position);
  edit([&](auto& graph) { graph.nodes.push_back(node); });
  wire(node.id, {});
  return true;
}

bool NodeGraphPanel::offerObjectDrop(const core::Uuid& target, core::Point position, QPoint screen) {
  if (!objectGraph()) return false;
  // Not modal: the drop finishes now and the choice is made in the popup.
  auto* menu = new QMenu(this);
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->setObjectName(QStringLiteral("nodeGraphObjectDropMenu"));
  menu->setToolTipsVisible(true);
  auto* properties = menu->addAction(QStringLiteral("Object Properties"));
  properties->setObjectName(QStringLiteral("nodeGraphDrop_properties"));
  properties->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphDropProperties")));
  connect(properties, &QAction::triggered, this, [this, target, position] { dropObjectProperties(target, position); });
  auto* image = menu->addAction(QStringLiteral("Object Image"));
  image->setObjectName(QStringLiteral("nodeGraphDrop_object_image"));
  image->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphObjectImage")));
  connect(image, &QAction::triggered, this, [this, target, position] { dropObjectImage(target, position); });
  // The drop's own position: the cursor is not tracked during a Wayland drag.
  menu->popup(screen);
  return true;
}

void NodeGraphPanel::dropObjectProperties(const core::Uuid& target, core::Point position) {
  core::PropertyGraphNode node;
  node.id = core::make_uuid_v7();
  node.kind = core::PropertyGraphNodeKind::read_animated;
  node.position = position;
  node.reference.absolute = true;
  node.reference.target = target;
  if (const auto* object = editor_.session.document().object_of(target)) node.name = object->name + " Properties";
  edit([&](auto& graph) { graph.nodes.push_back(node); });
  canvas_->selectNode(node.id);
}

void NodeGraphPanel::dropObjectImage(const core::Uuid& target, core::Point position) {
  if (!objectGraph()) return;
  const auto ref = *current_;
  const auto added = editor_.effects.add_graph_fx_node(ref.owner, ref.tag, core::EffectType::object_image, position);
  if (!added.ok) {
    failed_(QString::fromStdString(added.message));
    return;
  }
  // The dropped object is the Source; the object carrying the graph is the default (empty).
  if (const auto selected = editor_.session.selected_effect(); selected && target != ref.owner) {
    core::EffectProperties source;
    source.object_image_source = std::optional<core::Uuid>{target};
    const auto result = editor_.effects.set_effect_properties({*selected}, source);
    if (!result.ok) failed_(QString::fromStdString(result.message));
  }
  changed_();
  refresh();
  if (const auto selected = editor_.session.selected_effect()) canvas_->selectNode(selected->effect);
}

void NodeGraphPanel::selectGraphFxMember() {
  const auto member_graph = memberGraph();
  if (!member_graph || canvas_->selectedNodes().size() != 1) return;
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  const auto* node = graph ? core::graph_node(*graph, canvas_->selectedNodes().front()) : nullptr;
  // A Repeat Begin shows its zone's settings, which its Repeat End holds.
  if (node && node->kind == core::PropertyGraphNodeKind::fx_repeat_begin) node = core::fx_graph_repeat_partner(*graph, *node);
  if (!node || !core::graph_member_node(node->kind)) return;
  // Inside a Node Group the member belongs to the group's definition.
  const auto result = editor_.session.select_effect(core::EffectSelection{member_graph->owner, node->id});
  if (!result.ok) failed_(QString::fromStdString(result.message));
}

}  // namespace vecto::ui::windows
