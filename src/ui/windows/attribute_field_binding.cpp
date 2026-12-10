#include "attribute_field_binding.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/image_field_source.hpp"
#include "../field_menu_command.hpp"
#include "../numeric_field.hpp"
#include "effector_field_creation_catalog.hpp"
#include "field_target_options.hpp"
#include "object_reference_picker.hpp"
#include "ui_icons.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/field_vector_targets.hpp"
#include "vecto/core/field_point_modes.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "../system_cursor.hpp"

#include <QtCore/QHash>
#include <QtGui/QActionGroup>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QMenu>
#include <optional>
#include <ranges>

namespace vecto::ui::windows {

struct AttributeFieldBinding::BoundLayer final {
  core::AnimationPropertyAddress target;
  core::Uuid layer;
  core::Uuid field;
};

AttributeFieldButton::AttributeFieldButton(QWidget* parent)
  : QAbstractButton(parent) {
  setObjectName(QStringLiteral("attributeFieldButton"));
  setCursor(system_cursor(Qt::ArrowCursor)); setFocusPolicy(Qt::NoFocus);
  setAttribute(Qt::WA_NoSystemBackground);
}

void AttributeFieldButton::enterEvent(QEnterEvent* event) { QAbstractButton::enterEvent(event); update(); }

void AttributeFieldButton::leaveEvent(QEvent* event) { QAbstractButton::leaveEvent(event); update(); }

void AttributeFieldButton::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  const auto glyph = rect().adjusted(8, 8, -8, -8);
  const auto color = isEnabled() && underMouse() ? QByteArrayLiteral("#FFFFFF") :
      property("fieldBound").toBool() ? QByteArrayLiteral("#F09A52") : QByteArrayLiteral("#858B88");
  painter.drawPixmap(glyph.topLeft(), ui_icon_pixmap(u"shapes", glyph.size(), color, devicePixelRatioF()));
}

AttributeFieldBinding::AttributeFieldBinding(core::EditorServices& editor, ui::ScrubbableDoubleSpinBox* field,
    std::function<void()> changed, std::function<void(QString)> failed)
  : QObject(field), editor_(editor), field_(field),
      line_(dynamic_cast<ui::NumericLineEdit*>(field->findChild<QLineEdit*>())),
      original_field_drops_(field->acceptDrops()), original_line_drops_(line_->acceptDrops()),
      changed_(std::move(changed)), failed_(std::move(failed)) {
  button_ = new AttributeFieldButton(field);
  button_->hide();
  field_->installEventFilter(this);
  line_->installEventFilter(this);
  button_->installEventFilter(this);
  connect(button_, &QAbstractButton::clicked, this, [this] { activate(); });
}

AttributeFieldBinding::~AttributeFieldBinding() {
  // The line edit can die before this sibling QObject while the spin box's
  // QWidget destructor is still running. Guard the actual editor, too.
  if (line_) line_->setTrailingWidget(nullptr);
  delete button_;
}

void AttributeFieldBinding::refresh(const std::vector<core::AnimationPropertyAddress>& addresses) {
  targets_.clear();
  for (auto address : addresses) {
    if (address.property.starts_with("effect.") || address.property.starts_with("audio_fx.")) {
      const auto start = address.property.find('.') + 1;
      const auto dot = address.property.find('.', start);
      if (dot == std::string::npos) continue;
      const core::Uuid effect{address.property.substr(start, dot - start)};
      if (core::field_effect_definition(editor_.session.document(), effect) != address.owner) continue;
      address = {effect, address.property.substr(dot + 1)};
    }
    if(address.property.starts_with("surface_material_tag.")) {
      const auto dot=address.property.find('.',21);
      if(dot==std::string::npos)continue;
      const core::Uuid id{address.property.substr(21,dot-21)};
      const auto* tag=editor_.session.document().surface_materials.find_tag(id);
      if(!tag || tag->owner!=address.owner)continue;
      address.owner=id;
    }
    const auto& document = editor_.session.displayed_document();
    if (const auto* deformer = document.find_bend(address.owner);
        deformer && address.property == core::deformer_primary_field_property(deformer->kind))
      address.property = std::string(core::kModifierFieldInfluence);
    const auto options = field_target_options(document, address.owner);
    if (std::ranges::find(options, address.property, &ModifierTargetOption::property) == options.end()) continue;
    if (std::ranges::find(targets_, address) == targets_.end()) targets_.push_back(std::move(address));
  }
  const bool available = !targets_.empty();
  field_->setTrailingWidget(available ? button_.data() : nullptr);
  button_->setVisible(available);
  field_->setAcceptDrops(available || original_field_drops_);
  line_->setAcceptDrops(available || original_line_drops_);
  button_->setAcceptDrops(available);
  updateState();
}

void AttributeFieldBinding::addContextActions(QMenu& menu) {
  if (targets_.empty() || boundFields().empty()) return;
  auto* disconnect = menu.addAction(QStringLiteral("Disconnect from Field"));
  disconnect->setObjectName(QStringLiteral("disconnectAttributeField"));
  disconnect->setEnabled(field_->isEnabled() && !field_->isReadOnly());
  connect(disconnect, &QAction::triggered, this, [this, targets = targets_] {
    ui::run_field_menu_command(field_, this, [this, targets] { disconnectTargets(targets); });
  });
  addPointActions(menu, boundLayers());
  auto* reveal = menu.addAction(QStringLiteral("Show in Fields List\tMiddle-click"));
  reveal->setObjectName(QStringLiteral("showAttributeFieldLayer"));
  reveal->setToolTip(QStringLiteral("Open the Fields tab with this attribute's Field layer selected"));
  connect(reveal, &QAction::triggered, this, [this] {
    ui::run_field_menu_command(field_, this, [this] { revealInFieldList(); });
  });
}

// Points and Detail of the bound layers, as in the Fields list (field_point_modes.hpp).
void AttributeFieldBinding::addPointActions(QMenu& menu, const std::vector<BoundLayer>& bound) {
  const auto& document = editor_.session.displayed_document();
  std::vector<BoundLayer> layers;
  std::vector<const core::FieldAssignment*> values;
  std::vector<core::FieldPointModes> modes;
  for (const auto& entry : bound) {
    const auto offered = core::field_point_modes(document, entry.target.owner);
    if (!offered) continue;
    const auto* list = core::field_layers(document, entry.target.owner);
    const auto* layer = list ? core::find_field_layer(*list, entry.layer) : nullptr;
    if (!layer || std::ranges::find(values, layer) != values.end()) continue;
    layers.push_back(entry); values.push_back(layer); modes.push_back(*offered);
  }
  if (layers.empty()) return;
  const auto uniform = [&](auto member) -> std::optional<int> {
    const auto first = int(std::invoke(member, *values.front()));
    return std::ranges::all_of(values, [&](const auto* layer) { return int(std::invoke(member, *layer)) == first; })
        ? std::optional{first} : std::nullopt;
  };
  const bool editable = field_->isEnabled() && !field_->isReadOnly();
  auto* points = menu.addMenu(QStringLiteral("Field Points"));
  points->setObjectName(QStringLiteral("attributeFieldPointsMenu"));
  points->setToolTipsVisible(true);
  points->setEnabled(editable);
  struct Item final { QString label; std::string_view tip; int value; };
  const auto add_group = [&](const std::vector<Item>& items, std::optional<int> current, const char* name, auto apply) {
    auto* group = new QActionGroup(points); group->setExclusive(true);
    for (const auto& item : items) {
      auto* action = points->addAction(item.label); action->setCheckable(true); action->setChecked(current == item.value);
      action->setToolTip(QString::fromUtf8(item.tip.data(), qsizetype(item.tip.size())));
      action->setObjectName(QStringLiteral("%1%2").arg(QLatin1StringView(name)).arg(item.value));
      group->addAction(action);
      connect(action, &QAction::triggered, this, [this, layers, apply, value = item.value] {
        ui::run_field_menu_command(field_, this, [this, layers, apply, value] {
          editLayers(layers, [&](core::FieldAssignment& layer) { apply(layer, value); });
        });
      });
    }
    return group;
  };
  // Per Object and Detail only where every bound owner offers them.
  const auto& first = modes.front();
  using Sampling = core::FieldPointSampling;
  std::vector<Item> sampling{{QStringLiteral("Default"), first.default_tip, int(Sampling::automatic)},
                             {QStringLiteral("Whole Object"), first.whole_tip, int(Sampling::whole_object)}};
  if (std::ranges::all_of(modes, &core::FieldPointModes::per_object))
    sampling.push_back({QStringLiteral("Per Object"), "Read once at the center of each input object, so each object "
        "changes as a whole and turns about its own pivot.", int(Sampling::per_object)});
  sampling.push_back({QStringLiteral("Per Point"), first.point_tip, int(Sampling::per_point)});
  add_group(sampling, uniform(&core::FieldAssignment::point_sampling), "attributeFieldPointSampling",
      [](core::FieldAssignment& layer, int value) { layer.point_sampling = static_cast<Sampling>(value); });
  if (!std::ranges::all_of(modes, &core::FieldPointModes::detail)) return;
  points->addSection(QStringLiteral("Detail"));
  auto* detail = add_group({{QStringLiteral("Smooth"), "Straight edges bend with the Field and curves gain points where "
                                 "it varies.", int(core::FieldPointDetail::smooth)},
                            {QStringLiteral("Fast"), "Constant cost: only the existing points move, so strong Field "
                                 "changes look coarser.", int(core::FieldPointDetail::fast)}},
      uniform(&core::FieldAssignment::point_detail), "attributeFieldPointDetail",
      [](core::FieldAssignment& layer, int value) { layer.point_detail = static_cast<core::FieldPointDetail>(value); });
  // Detail applies only where a layer is read per point.
  detail->setEnabled(std::ranges::any_of(std::views::iota(std::size_t{}, layers.size()), [&](std::size_t i) {
    return core::field_layer_point_sampling(document, layers[i].target.owner, *values[i]) == Sampling::per_point;
  }));
}

void AttributeFieldBinding::editLayers(const std::vector<BoundLayer>& layers,
                                       const std::function<void(core::FieldAssignment&)>& edit) {
  std::vector<std::pair<core::Uuid, std::vector<core::FieldAssignment>>> lists;
  for (const auto& entry : layers) {
    auto list = std::ranges::find(lists, entry.target.owner, &decltype(lists)::value_type::first);
    if (list == lists.end()) {
      const auto* shown = core::field_layers(editor_.session.displayed_document(), entry.target.owner);
      if (!shown) continue;
      list = lists.emplace(lists.end(), entry.target.owner, *shown);
    }
    if (auto* layer = core::find_field_layer(list->second, entry.layer)) edit(*layer);
  }
  finish(editor_.fields.set_field_layer_lists(std::move(lists)));
}

void AttributeFieldBinding::revealInFieldList() {
  const auto layers = boundLayers();
  if (layers.empty()) return;
  if (!reveal_field_layer(field_, layers.front().target.owner, layers.front().layer) && failed_)
    failed_(QStringLiteral("No Fields list is available for this attribute"));
}

bool AttributeFieldBinding::eventFilter(QObject* watched, QEvent* event) {
  // Middle-click on the bound Field icon shows its layer in the Fields list.
  if (watched == button_ && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease ||
                             event->type() == QEvent::MouseButtonDblClick) &&
      static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton) {
    if (event->type() == QEvent::MouseButtonRelease && button_->rect().contains(static_cast<QMouseEvent*>(event)->position().toPoint()) &&
        !boundFields().empty())
      ui::run_field_menu_command(field_, this, [this] { revealInFieldList(); });
    return true;
  }
  if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove && event->type() != QEvent::Drop) return false;
  auto* drop = static_cast<QDropEvent*>(event);
  if (!drop->mimeData()->hasFormat(kObjectReferenceMime)) return false;
  const auto source = object_reference_from_mime(drop->mimeData());
  const auto& document = editor_.session.document();
  const auto* object = source ? document.find_field(*source) : nullptr;
  const bool image = source && core::is_image_field_source(document, *source);
  // A dropped curve becomes a new Path Field that references it.
  const bool curve = source && (document.find_path(*source) || document.find_primitive(*source));
  const auto kind = image ? std::optional{core::FieldKind::image} : curve ? std::optional{core::FieldKind::path} :
      object ? std::optional{object->kind} : std::nullopt;
  if (!kind || !accepts(*kind)) { drop->ignore(); return true; }
  drop->setDropAction(Qt::CopyAction); drop->accept();
  if (graphFxTargets()) {
    // A graph FX node reads a dropped Field through an Object Properties node (MAT-012).
    if (!object) { drop->ignore(); return true; }
    if (event->type() == QEvent::Drop)
      ui::run_field_menu_command(field_, this, [this, source = *source, name = object->name] {
        editGraphFxTargets([&](core::NodeGraphTag& graph, const core::AnimationPropertyAddress& target) {
          std::string refusal;
          (void)core::add_graph_fx_field_reader(graph, target.owner,
                                                target.property, source, name + " Properties", refusal);
          return refusal;
        });
      });
    return true;
  }
  if (event->type() == QEvent::Drop) {
    // Keep displayed owners: Object Manager selects the dragged Field first.
    const auto targets = targets_;
    ui::run_field_menu_command(field_, this, [this, targets, source = *source] {
      std::vector<core::FieldLayerInsertion> destinations;
      for (const auto& target : targets) if (const auto* layers = core::field_layers(editor_.session.document(), target.owner))
        destinations.push_back({target.owner, {}, static_cast<std::size_t>(std::ranges::count_if(*layers,
            [](const auto& layer) { return !layer.parent_id; }))});
      if (!destinations.empty()) finish(editor_.fields.drop_field_object(source, std::move(destinations), {targets.front().property}));
    });
  }
  return true;
}

bool AttributeFieldBinding::accepts(core::FieldKind kind) const {
  return field_->isEnabled() && !field_->isReadOnly() && !targets_.empty() &&
      std::ranges::all_of(targets_, [&](const auto& target) {
        return core::field_layers(editor_.session.document(), target.owner) &&
            core::effect_owner_accepts_field(editor_.session.document(), target.owner, kind, target.property) &&
            core::field_owner_editable(editor_.session.document(), target.owner);
      });
}

auto AttributeFieldBinding::boundLayers() const -> std::vector<BoundLayer> {
  std::vector<BoundLayer> result;
  const auto& document = editor_.session.document();
  for (const auto& target : targets_) if (const auto* layers = core::field_layers(document, target.owner)) {
    auto resolved = *layers;
    if (const auto effect = core::field_effect(document, target.owner))
      for (const auto& entry : *document.effects.effect_entries(effect->definition, effect->effect))
        if (entry.id == target.owner) { resolved = core::effect_field_layers(entry); break; }
    for (const auto& layer : core::field_layers_for_target(resolved, target.property))
      if (layer.kind == core::FieldLayerKind::source &&
          (document.find_field(layer.field_id) || graphFxGraph(target)) &&
          std::ranges::find(result, std::pair{target.owner, layer.id}, [](const BoundLayer& bound) {
            return std::pair{bound.target.owner, bound.layer};
          }) == result.end()) result.push_back({target, layer.id, layer.field_id});
  }
  return result;
}

std::vector<core::Uuid> AttributeFieldBinding::boundFields() const {
  std::vector<core::Uuid> result;
  for (const auto& layer : boundLayers())
    if (std::ranges::find(result, layer.field) == result.end()) result.push_back(layer.field);
  return result;
}

void AttributeFieldBinding::updateState() {
  const auto bound = boundFields();
  const QVariant state{!bound.empty()};
  if (button_->property("fieldBound") != state) {
    button_->setProperty("fieldBound", state);
    button_->update();
  }
  button_->setEnabled(!bound.empty() || accepts(core::FieldKind::linear));
  const auto tip = bound.empty() ? QStringLiteral("Create and assign Field · or drop a Field, Image, Paint Layer or Drawing Layer")
      : QStringLiteral("Select bound Field · middle-click to show in Fields list · right-click for options");
  if (button_->toolTip() != tip) button_->setToolTip(tip);
  if (button_->accessibleName() != tip) button_->setAccessibleName(tip);
}

void AttributeFieldBinding::activate() {
  const auto bound = boundFields();
  if (graphFxTargets()) {
    // A graph FX node: its wired Field's layer, or a new Field node wired into the parameter.
    if (!bound.empty()) { ui::run_field_menu_command(field_, this, [this] { revealInFieldList(); }); return; }
    auto* menu = new QMenu(button_); menu->setObjectName(QStringLiteral("attributeFieldMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    add_field_creation_actions(*menu, [this](core::FieldKind kind) {
          return accepts(kind) && core::graph_field_type("field." + std::string(core::field_kind_name(kind)));
        },
        [this, guard = QPointer<AttributeFieldBinding>(this)](core::FieldKind kind) {
          if (!guard) return;
          ui::run_field_menu_command(field_, this, [this, kind] {
            editGraphFxTargets([kind](core::NodeGraphTag& graph, const core::AnimationPropertyAddress& target) {
              std::string refusal;
              (void)core::add_graph_fx_field_node(graph, target.owner,
                                                  target.property, kind, refusal);
              return refusal;
            });
          });
        });
    menu->popup(button_->mapToGlobal(QPoint(0, button_->height())));
    return;
  }
  if (!bound.empty()) {
    ui::run_field_menu_command(field_, this, [this, bound] { finish(editor_.session.set_selection(bound, bound.front())); });
    return;
  }
  auto* menu = new QMenu(button_); menu->setObjectName(QStringLiteral("attributeFieldMenu"));
  menu->setAttribute(Qt::WA_DeleteOnClose);
  add_field_creation_actions(*menu, [this](core::FieldKind kind) { return accepts(kind); },
      [this, guard = QPointer<AttributeFieldBinding>(this), targets = targets_](core::FieldKind kind) {
        if (!guard) return;
        ui::run_field_menu_command(field_, this, [this, kind, targets] {
          std::vector<core::Uuid> owners;
          for (const auto& target : targets) owners.push_back(target.owner);
          finish(editor_.fields.create_field(kind, core::CreationMode::child, {targets.front().property}, {}, std::move(owners)));
        });
      });
  menu->popup(button_->mapToGlobal(QPoint(0, button_->height())));
}

std::optional<core::NodeGraphRef> AttributeFieldBinding::graphFxGraph(const core::AnimationPropertyAddress& target) const {
  const auto& document = editor_.session.document();
  const auto effect = core::field_effect(document, target.owner);
  if (!effect) return std::nullopt;
  const auto* graph = core::graph_effect_tag(document, effect->definition, effect->effect);
  if (!graph) return std::nullopt;
  return core::NodeGraphRef{effect->definition, graph->id};
}

bool AttributeFieldBinding::graphFxTargets() const {
  return !targets_.empty() && std::ranges::all_of(targets_, [this](const auto& target) { return graphFxGraph(target).has_value(); });
}

void AttributeFieldBinding::editGraphFxTargets(
    const std::function<std::string(core::NodeGraphTag&, const core::AnimationPropertyAddress&)>& edit) {
  std::vector<std::pair<core::NodeGraphRef, core::NodeGraphTag>> graphs;
  for (const auto& target : targets_) {
    const auto ref = graphFxGraph(target);
    if (!ref) continue;
    auto found = std::ranges::find(graphs, *ref, &std::pair<core::NodeGraphRef, core::NodeGraphTag>::first);
    if (found == graphs.end()) {
      const auto* graph = core::node_graph(editor_.session.document(), *ref);
      if (!graph) continue;
      found = graphs.insert(graphs.end(), {*ref, *graph});
    }
    // Targets name the FX node (its member id) and the parameter.
    if (const auto refusal = edit(found->second, target); !refusal.empty()) {
      finish({false, refusal});
      return;
    }
  }
  for (auto& [ref, graph] : graphs) finish(editor_.node_graphs.replace_node_graph(ref, std::move(graph)));
}

void AttributeFieldBinding::disconnectTargets(const std::vector<core::AnimationPropertyAddress>& targets) {
  if (graphFxTargets()) {
    // Unwiring the parameter's Field socket removes its layer (graph_effects.hpp).
    const auto chosen = targets;
    editGraphFxTargets([&chosen](core::NodeGraphTag& graph, const core::AnimationPropertyAddress& target) {
      const auto& member = target.owner;
      const auto& field = target.property;
      const bool listed = std::ranges::find(chosen, target) != chosen.end();
      auto node = std::ranges::find(graph.nodes, member, &core::PropertyGraphNode::id);
      if (!listed || node == graph.nodes.end()) return std::string{};
      if (const auto port = core::graph_fx_field_port(*node, field); port && *port < node->inputs.size())
        node->inputs[*port].reset();
      return std::string{};
    });
    return;
  }
  std::vector<std::pair<core::Uuid, std::vector<core::FieldAssignment>>> lists;
  for (const auto& target : targets) {
    const auto* layers = core::field_layers(editor_.session.document(), target.owner); if (!layers) continue;
    const auto options = field_target_options(editor_.session.document(), target.owner);
    const auto option = std::ranges::find(options, target.property, &ModifierTargetOption::property);
    const bool included_in_all = option == options.end() || option->included_in_all;
    auto values = *layers;
    for (auto& layer : values) {
      if (!core::field_assignment_affects(layer, target.property)) continue;
      if (std::ranges::find(layer.target_properties, "*") != layer.target_properties.end()) {
        if (!included_in_all) continue;
        layer.target_properties.clear();
        for (const auto& parameter : options)
          if (parameter.included_in_all) layer.target_properties.push_back(parameter.property);
      }
      // A compound XY entry also covers this component: keep only the other one.
      if (auto vector = core::field_vector_component(target.property);
          vector && std::erase(layer.target_properties, vector->property)) {
        const std::string other{target.property == vector->x ? vector->y : vector->x};
        if (std::ranges::find(layer.target_properties, other) == layer.target_properties.end())
          layer.target_properties.push_back(other);
      }
      std::erase(layer.target_properties, target.property);
    }
    // Empty target lists retain layer identity and animated remap/strength data.
    lists.emplace_back(target.owner, std::move(values));
  }
  finish(editor_.fields.set_field_layer_lists(std::move(lists)));
}

void AttributeFieldBinding::finish(const core::ActionResult& result) {
  if (!result.ok) { if (failed_) failed_(QString::fromStdString(result.message)); return; }
  updateState();
  const auto changed = changed_; if (changed) changed();
}

}  // namespace vecto::ui::windows
