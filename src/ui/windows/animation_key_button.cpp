#include "attribute_tooltips.hpp"
#include "animation_key_button.hpp"
#include "authored_field_presentation.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/physics.hpp"
#include "../../application/motion_path_job.hpp"
#include "../../geometry/growth_internal.hpp"
#include "animation_field_surface.hpp"
#include "attribute_field_binding.hpp"
#include "timeline_reveal_event.hpp"
#include "vecto/core/length_properties.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/instance_view_animation.hpp"
#include "vecto/core/session_commands.hpp"
#include "mixed_value_widgets.hpp"
#include "node_fx_controls.hpp"
#include "solved_camera_field.hpp"
#include "tracking_field_link.hpp"
#include "data_link_picker.hpp"
#include "../field_menu_command.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QAction>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {

AnimationKeyButton::AnimationKeyButton(core::EditorServices& editor, std::string property,
                   std::function<void()> changed,
                   std::function<void(QString)> failed,
                   ui::ScrubbableDoubleSpinBox* field,
                   QWidget* parent)
  : QWidget(parent), editor_(editor), property_(std::move(property)),
      changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("animationFieldBinding"));
  setProperty("animationFieldBinding", true);
  setAccessibleName(QStringLiteral("Keyframe %1")
                        .arg(QString::fromStdString(property_)));
  setToolTip(QStringLiteral("Set or update key at the current frame"));
  setFixedSize(0,0); setFocusPolicy(Qt::NoFocus); hide();
  if(field) bindField(field);
  refresh();
}

void AnimationKeyButton::setVisible(bool) { QWidget::setVisible(false); }

QWidget* AnimationKeyButton::boundField() const {return bound_field_;}

void AnimationKeyButton::bindField(QWidget* field) {
  if(!field || bound_field_==field) return;
  releaseField();
  bound_field_=field;
  base_description_=field->accessibleDescription();
  surface_=new AnimationFieldSurface(field);
  const QPointer<AnimationKeyButton> alive(this);
  if(auto* numeric=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(field)) {
    numeric->setAnimationKeyCallback([alive]{if(alive && alive->isEnabled()) alive->run(core::ComponentKeyCommand::set);});
    field_binding_=new AttributeFieldBinding(editor_,numeric,changed_,failed_);
    node_binding_=new AttributeNodeBinding(editor_,numeric,changed_,failed_);
  }
  interaction_=new AnimationFieldInteraction(field,[alive](QMenu& menu) {
    if(alive) alive->addAnimationActions(menu);
  },[alive] {if(alive && alive->isEnabled()) alive->run(core::ComponentKeyCommand::set);});
  refresh();
}

AnimationKeyButton::~AnimationKeyButton() {
  // A key button parented to its own field (a choice) dies inside the field's destructor: the
  // half-destroyed field is left alone (unlocking a solved one would walk its dying children).
  if (bound_field_ && bound_field_->isAncestorOf(this)) bound_field_ = nullptr;
  releaseField(); delete link_flyout_.data();
}

void AnimationKeyButton::addLinkActions(QMenu& parent) {
  const auto& document=editor_.session.document();
  const auto links_writing=[&](const core::Uuid& owner,std::string_view property) {
    std::vector<core::NodeGraphRef> found;
    for(const auto& ref : core::graphs_writing_property(document,owner,property))
      if(const auto* tag=core::node_graph(document,ref); tag && core::property_link(document,ref.owner,*tag)) found.push_back(ref);
    return found;
  };
  std::vector<core::AnimationPropertyAddress> unlinked,preferred;
  std::vector<core::NodeGraphRef> links;
  bool whole_vector{};
  for(const auto& address : graphTargets(targets())) {
    const auto writing=links_writing(address.owner,address.property);
    for(const auto& ref : writing)
      if(std::ranges::find(links,ref)==links.end()) links.push_back(ref);
    if(!writing.empty() || !core::property_link_target(document,address.owner,address.property)) continue;
    unlinked.push_back(address);
    // A Vec2D component links the whole pair unless its other component already has a link.
    const auto vector=core::property_link_whole_vector(document,address.owner,address.property);
    if(!vector || !core::property_link_target(document,address.owner,vector->id) ||
       !links_writing(address.owner,core::graph_property_first(*vector)).empty() ||
       !links_writing(address.owner,vector->second).empty()) {
      preferred.push_back(address);
      continue;
    }
    const core::AnimationPropertyAddress pair{address.owner,vector->id};
    if(std::ranges::find(preferred,pair)==preferred.end()) preferred.push_back(pair);
    whole_vector=true;
  }
  // Link to Data Source (data-sources.md 8.1): every keyable field a data link can drive.
  auto data_targets=data_link_requests(document,graphTargets(targets()));
  if(unlinked.empty() && links.empty() && data_targets.empty()) return;
  parent.setToolTipsVisible(true);
  const auto add_link=[&](const QString& text,const QString& name,std::vector<core::AnimationPropertyAddress> chosen) {
    auto* link=parent.addAction(text);
    link->setObjectName(name);
    link->setToolTip(attribute_tooltip(name));
    link->setEnabled(isEnabled());
    connect(link,&QAction::triggered,this,[this,chosen=std::move(chosen)] {
      ui::run_field_menu_command(bound_field_,this,[this,chosen] {
        const auto result=editor_.node_graphs.link_property(chosen);
        if(!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
        if(result.ok) QTimer::singleShot(0,this,[this] { showLinkControls(); });
      });
    });
  };
  if(!unlinked.empty()) add_link(QStringLiteral("Link Property"),QStringLiteral("linkProperty"),preferred);
  if(whole_vector) {
    const auto& first=unlinked.front().property;
    const bool second=first.ends_with(".y") || first.ends_with("_y");
    add_link(second ? QStringLiteral("Link Y Only") : QStringLiteral("Link X Only"),QStringLiteral("linkPropertyComponent"),unlinked);
  }
  // Link to Track (motion tracking): the sampler arms as the link controls open.
  add_track_link_actions(parent,editor_,graphTargets(targets()),bound_field_,this,isEnabled(),changed_,failed_,
      [this] { QTimer::singleShot(0,this,[this] { showLinkControls(); }); });
  const QPointer<AnimationKeyButton> alive(this);
  add_data_link_action(parent,editor_,std::move(data_targets),bound_field_,isEnabled(),changed_,failed_,[alive] {
    if(alive) QTimer::singleShot(0,alive,[alive] { if(alive) alive->showLinkControls(); });
  });
  if(links.empty()) return;
  auto* settings=parent.addAction(QStringLiteral("Link Settings…"));
  settings->setObjectName(QStringLiteral("linkPropertySettings"));
  connect(settings,&QAction::triggered,this,[this] { QTimer::singleShot(0,this,[this] { showLinkControls(); }); });
  auto* reverse=parent.addAction(QStringLiteral("Reverse Link Direction"));
  reverse->setObjectName(QStringLiteral("linkPropertyReverse"));
  reverse->setToolTip(attribute_tooltip(QStringLiteral("linkPropertyReverse")));
  reverse->setEnabled(isEnabled() && std::ranges::all_of(links, [this](const auto& ref) {
    const auto& document=editor_.session.document();
    const auto* tag=core::node_graph(document,ref);
    const auto link=tag ? core::property_link(document,ref.owner,*tag) : std::nullopt;
    return link && !link->track && link->source && !link->source_property.empty();
  }));
  connect(reverse,&QAction::triggered,this,[this,links] {
    ui::run_field_menu_command(bound_field_,this,[this,links] {
      const auto result=editor_.node_graphs.reverse_property_links(links);
      if(!result.ok) failed_(QString::fromStdString(result.message));
      changed_();
    });
  });
  auto* disconnect=parent.addAction(links.size()==1 ? QStringLiteral("Disconnect Link") : QStringLiteral("Disconnect Links"));
  disconnect->setObjectName(QStringLiteral("linkPropertyDisconnect"));
  disconnect->setEnabled(isEnabled());
  connect(disconnect,&QAction::triggered,this,[this,links] {
    ui::run_field_menu_command(bound_field_,this,[this,links] {
      const auto result=editor_.node_graphs.disconnect_property_links(links);
      if(!result.ok) failed_(QString::fromStdString(result.message));
      changed_();
    });
  });
}

void AnimationKeyButton::showLinkControls() {
  if(!bound_field_ || !bound_field_->isVisible()) return;
  if(!link_flyout_) link_flyout_=new NodeFxFlyout(editor_,changed_,failed_);
  link_flyout_->setAnchor(bound_field_);
  link_flyout_->showFor(*bound_field_,graphTargets(targets()));
}

void AnimationKeyButton::setFeedbackWidget(QWidget* widget) {
  if(!widget || !bound_field_ || (surface_ && surface_->parentWidget()==widget)) return;
  delete surface_.data();
  surface_=new AnimationFieldSurface(widget);
  refresh();
}

void AnimationKeyButton::setAddressProvider(AddressProvider provider) { addresses_=std::move(provider); refresh(); }

void AnimationKeyButton::setBeforeCommand(std::function<void()> callback) { before_command_ = std::move(callback); }

void AnimationKeyButton::setAvailable(bool available) {
  setProperty("animationKeyAvailable",available);
  const auto mode=property("animationModeVisible");
  setVisible(available && (!mode.isValid() || mode.toBool()));
}

// An FX parameter an FX Graph wire drives (docs/features/fx-graph.md, section 15). Each
// object carrying the Style has its own result: the tip names the selected object's, else
// the first's. The field keeps showing and editing its own value, like other driven fields.
static QString fx_graph_driven_tip(core::EditorServices& editor, const core::AnimationPropertyAddress& address,
                                   const core::GraphEvaluation& evaluation) {
  const auto selected = editor.session.selection().primary;
  const core::GraphEvaluation::FxOverride* shown{};
  for (const auto& driven : evaluation.fx_overrides)
    if (driven.sample.owner == address.owner && driven.sample.property == address.property &&
        (!shown || (selected && driven.object == *selected)))
      shown = &driven;
  if (!shown) return {};
  const auto& document = editor.session.document();
  QString graph_name = QStringLiteral("FX Graph");
  if (const auto* definition = document.appearance.find_style_definition(address.owner))
    for (const auto& effect : definition->effects) {
      if (effect.type != core::EffectType::fx_graph || effect.graph.unset()) continue;
      const bool member = std::ranges::any_of(effect.graph->nodes, [&](const core::PropertyGraphNode& node) {
        return address.property.starts_with(core::effect_animation_property(node.id, ""));
      });
      if (member && !effect.group_name.empty()) graph_name = QString::fromStdString(effect.group_name);
    }
  const auto* object = document.object_of(shown->object);
  const auto text = [](const auto& value) {
    return std::visit([](const auto& v) { return QString::fromStdString(core::graph_value_text(core::GraphValue{v})); }, value);
  };
  const auto own = core::animation_base_value(editor.session.displayed_document(), address.owner, address.property);
  return QStringLiteral("Graph-driven by %1 on %2 · Animated %3 → Result %4. This field edits the underlying animation/base value.")
      .arg(graph_name, object ? QString::fromStdString(object->name) : QStringLiteral("—"), own ? text(*own) : QStringLiteral("—"),
           text(shown->sample.value));
}

void AnimationKeyButton::refresh() { refresh(shownTargets()); }

void AnimationKeyButton::refresh(const std::vector<core::AnimationPropertyAddress>& addresses,
             bool known_editable) {
  const auto presentation = authored_field_presentation(editor_, addresses, known_editable);
  const auto eligible = presentation.eligible, tracked = presentation.tracked,
      current = presentation.current, disabled = presentation.disabled;
  const bool color = presentation.color, color_property = presentation.color_property,
      editable = presentation.editable, swatch_linked = presentation.swatch_linked;
  if(field_binding_) field_binding_->refresh(addresses);
  if(node_binding_) node_binding_->refresh(graphTargets(addresses));
  if(auto* field=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(bound_field_.data())) {
    const auto property=addresses.empty() ? std::string_view(property_) : std::string_view(addresses.front().property);
    const auto units = authored_field_units(editor_, property);
    field->setLengthUnit(units.unit, units.pixels_per_value);
  }
  using State=AnimationFieldSurface::State;
  const auto state = presentation.state;
  QString graph_tip;
  for (const auto& address : addresses) for (const auto& write : editor_.node_graphs.graph_evaluation().writes)
    if (write.owner == address.owner && core::graph_properties_overlap(editor_.session.document(), address.owner, address.property, write.property)) {
      QString source;
      for (const auto& inspection : editor_.node_graphs.graph_evaluation().order) if (inspection.node == write.track) {
        const auto* owner = editor_.session.document().object_of(inspection.graph.owner);
        const auto* graph = core::node_graph(editor_.session.document(), inspection.graph);
        if (owner && graph) source = QString::fromStdString(owner->name + " / " + graph->name);
        break;
      }
      const auto before = core::animation_base_value(editor_.session.displayed_document(), write.owner, write.property);
      const auto text = [](const auto& value) { return std::visit([](const auto& v) { return QString::fromStdString(core::graph_value_text(core::GraphValue{v})); }, value); };
      if (!graph_tip.isEmpty()) graph_tip += '\n';
      graph_tip += QString("Graph-driven by %1 · Animated %2 → Result %3. This field edits the underlying animation/base value.")
          .arg(source, before ? text(*before) : QString("—"), text(write.value));
    }
  for (const auto& address : addresses)
    if (const auto tip = fx_graph_driven_tip(editor_, address, editor_.node_graphs.graph_evaluation()); !tip.isEmpty())
      graph_tip += (graph_tip.isEmpty() ? QString{} : QStringLiteral("\n")) + tip;
  // A Solved Camera's channels show the solve's result, read-only and undimmed (solved_camera_field.hpp);
  // every other graph-driven field keeps showing and editing its base value.
  const auto solved = solved_field_state(editor_, addresses);
  if (solved.solved) graph_tip = solved.tip;
  else if (!solved.tip.isEmpty()) graph_tip += '\n' + solved.tip;
  const bool overridden = std::ranges::any_of(addresses, [](const core::AnimationPropertyAddress& address) {
    return address.property.starts_with("instance.override.");
  });
  // A selected Instance's source setting without its own value follows the master and stays locked.
  const bool locked = !overridden && linkedToMaster(addresses);
  if(surface_) surface_->setState(solved.solved ? State::none : state,color && !dynamic_cast<ui::ScrubbableDoubleSpinBox*>(bound_field_.data()),
                                  !graph_tip.isEmpty(),overridden,solved.solved);
  // While a layer is the key target, a property it cannot hold is dimmed and takes no edits.
  const bool layer_refused = !presentation.layer_refusal.empty();
  AnimationFieldInteraction::setLinkLocked(bound_field_, locked || solved.solved || layer_refused, !solved.solved);
  if (bound_field_) bound_field_->setProperty("layerRefusedField", layer_refused);
  setEnabled(eligible != 0 && editable && !swatch_linked && !solved.solved && !layer_refused);
  if (bound_field_) showSolved(solved, addresses);
  const QString description=state==State::mixed ? QStringLiteral("mixed animation states")
      : state==State::disabled ? QStringLiteral("animation track disabled")
      : state==State::current ? QStringLiteral("key on current frame")
      : state==State::between ? QStringLiteral("animated; no key on current frame")
      : QStringLiteral("not animated");
  QString tip=description;
  if(state==State::mixed) tip+=QStringLiteral(" (%1 current-frame keys, %2 disabled, %3 unanimated of %4 eligible)")
      .arg(current).arg(disabled).arg(eligible-tracked).arg(eligible);
  tip+=QStringLiteral(" · Alt-click label/surface to set key; right-click for animation actions");
  if (!graph_tip.isEmpty()) tip += '\n' + graph_tip;
  if (overridden) tip += QStringLiteral("\nLocalized for this Instance · right-click › Unlocalize to follow the master again");
  if (locked) tip = QStringLiteral("Linked to the master · right-click › Localize to edit it for this Instance");
  if (solved.solved) tip = solved.tip;
  if (swatch_linked) tip = QStringLiteral("Animate the swatch or Make Unique");
  else if (color_property)
    tip += QStringLiteral(" · OKLCH hue interpolation preserves chroma; output gamut conversion may alter displayed colors. Right-click for hue direction. Color Spline uses smooth ease-in/out.");
  if (layer_refused) tip = QString::fromStdString(presentation.layer_refusal);
  // QWidget sends ToolTipChange even for the same text. Every authored graph
  // field refreshes here; avoid routing unchanged metadata through all filters.
  if (toolTip() != tip) setToolTip(tip);
  // Keep retained graph cards and accessibility bindings quiet when only the
  // evaluated geometry changes; publish field metadata only on a status change.
  if(bound_field_ && bound_field_->property("animationStatusTip").toString() != tip) {
    bound_field_->setProperty("graphDriven", !graph_tip.isEmpty());
    bound_field_->setProperty("graphStatusTip", graph_tip);
    bound_field_->setProperty("animationState",description);
    bound_field_->setProperty("animationStatusTip",tip);
    // Opt-in fields compose live descriptions from animationStatusTip changes.
    if (!bound_field_->property("dynamicAnimationDescription").toBool()) {
      const auto description = base_description_+QStringLiteral("\n")+tip;
      if (bound_field_->accessibleDescription() != description)
        bound_field_->setAccessibleDescription(description);
    }
  }
}

// Publishes the Solved Camera state on the field: set_numeric_mixed shows `solvedValue` instead of
// the base value the panels pass while `solvedField` is on; `solvedReadout` feeds the focal readout.
void AnimationKeyButton::showSolved(const SolvedFieldState& solved, const std::vector<core::AnimationPropertyAddress>& addresses) {
  const auto publish = [&](const char* name, const QVariant& value) {
    if (bound_field_->property(name) != value) bound_field_->setProperty(name, value);
  };
  const bool focal = !addresses.empty() && std::ranges::all_of(addresses, [](const auto& address) { return address.property == "camera.focal_length"; });
  publish("solvedField", solved.solved ? QVariant(true) : QVariant{});
  publish("solvedValue", solved.value ? QVariant(*solved.value) : QVariant{});
  publish("solvedReadout", focal && solved.tracker ? QVariant(solved_focal_readout(editor_.session.document(), *solved.tracker)) : QVariant{});
  if (auto* numeric = dynamic_cast<ui::ScrubbableDoubleSpinBox*>(bound_field_.data())) show_solved_number(*numeric, solved);
  // A solved choice (the Solved Camera's Lens Model) shows the published value, like a solved number.
  if (auto* combo = qobject_cast<QComboBox*>(bound_field_.data()); combo && solved.solved) {
    const QSignalBlocker block(combo);
    combo->setCurrentIndex(solved.text ? combo->findData(QString::fromStdString(*solved.text)) : -1);
  }
}

void AnimationKeyButton::releaseField() {
  if(bound_field_ && bound_field_->property("animationFieldInteraction").value<QObject*>()==interaction_.data()) {
    if(auto* numeric=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(bound_field_.data())) {
      numeric->setAnimationKeyCallback({}); numeric->setAuxiliaryTrailingWidget(nullptr);
    }
    if (!bound_field_->property("dynamicAnimationDescription").toBool())
      bound_field_->setAccessibleDescription(base_description_);
    bound_field_->setProperty("animationStatusTip",QVariant{});
    bound_field_->setProperty("animationState",QVariant{});
    bound_field_->setProperty("graphDriven",QVariant{}); bound_field_->setProperty("graphStatusTip",QVariant{});
    if (bound_field_->property("solvedField").toBool() || bound_field_->property("layerRefusedField").toBool())
      AnimationFieldInteraction::setLinkLocked(bound_field_, false);
    for (const char* name : {"solvedField", "solvedValue", "solvedReadout", "layerRefusedField"}) bound_field_->setProperty(name, QVariant{});
  }
  delete field_binding_; delete node_binding_; delete interaction_; delete surface_; bound_field_=nullptr;
}

void AnimationKeyButton::addAnimationActions(QMenu& parent) {
  refresh();
  if(field_binding_) field_binding_->addContextActions(parent);
  if(node_binding_) node_binding_->addContextActions(parent);
  addLinkActions(parent);
  // A selected Instance's source setting follows its master until localized (INSTANCE-002).
  const auto shown = shownTargets();
  const bool localized = std::ranges::any_of(shown, [](const auto& address) {
    return address.property.starts_with("instance.override.");
  });
  if (localized || linkedToMaster(shown)) {
    auto* localize = parent.addAction(localized ? QStringLiteral("Unlocalize") : QStringLiteral("Localize"));
    localize->setToolTip(localized ? QStringLiteral("Follow the master's value again")
                                   : QStringLiteral("Give this Instance its own value for this field"));
    connect(localize, &QAction::triggered, this, [this, localized] {
      afterMenu([this, localized] {
        std::vector<std::string> properties;
        for (const auto& address : targets()) properties.push_back(address.property);
        const auto& nodes = editor_.session.inspected_selection().view_nodes;
        apply(localized ? editor_.hierarchy.reset_instance_overrides(nodes, properties)
                        : editor_.hierarchy.localize_instance_fields(nodes, properties));
      });
    });
    parent.addSeparator();
  }
  auto* submenu=parent.addMenu(QStringLiteral("Animation"));
  auto& menu=*submenu;
  submenu->setEnabled(isEnabled());
  auto* hue = menu.addMenu(QStringLiteral("Color Hue Direction (OKLCH)"));
  bool color_track{};
  std::optional<core::ColorHueRoute> common_route;
  bool mixed_route{};
  for (const auto& [owner,property] : shownTargets()) {
    const auto* track = editor_.session.document().find_container_animation_track(owner,property);
    if (!track || track->value_type != core::AnimationValueType::color) continue;
    color_track = true;
    if (common_route && *common_route != track->color_hue_route) mixed_route = true;
    common_route = track->color_hue_route;
  }
  hue->menuAction()->setVisible(color_track);
  for (const auto route : {core::ColorHueRoute::shortest, core::ColorHueRoute::increasing,
                          core::ColorHueRoute::decreasing, core::ColorHueRoute::longest}) {
    auto label = QString::fromUtf8(core::color_hue_route_name(route).data());
    label[0] = label[0].toUpper();
    auto* action = hue->addAction(label);
    action->setCheckable(true);
    action->setChecked(!mixed_route && common_route == route);
    connect(action, &QAction::triggered, this,
        [this,route] { runMenu(core::ComponentKeyCommand::hue_route,route); });
  }
  auto* set = menu.addAction(QStringLiteral("Set Keyframe"));
  auto* clear = menu.addAction(QStringLiteral("Clear Keyframe at Current Frame"));
  menu.addSeparator();
  const auto addresses=shownTargets();
  for (const bool curves : {true, false}) {
    auto* reveal = menu.addAction(curves ? QStringLiteral("Show in F-Curve") : QStringLiteral("Show in Dopesheet"));
    reveal->setEnabled(std::ranges::any_of(addresses, [&](const auto& address) {
      const auto* track = editor_.session.document().find_container_animation_track(address.owner, address.property);
      return track && !track->keys.empty() && (!curves || track->value_type == core::AnimationValueType::number);
    }));
    connect(reveal, &QAction::triggered, this, [this, curves] {
      afterMenu([this, addresses = keyTargets(targets()), curves] {
        TimelineRevealEvent request(editor_, addresses, curves);
        if (before_command_) before_command_();
        QCoreApplication::sendEvent(qApp, &request);
      });
    });
  }
  menu.addSeparator();
  auto* copy = menu.addAction(QStringLiteral("Copy Animation Track"));
  auto* paste = menu.addAction(QStringLiteral("Paste Animation Track"));
  auto* clear_track = menu.addAction(QStringLiteral("Clear Animation Track"));
  if(property("animationCompound").toBool()) {
    set->setText(QStringLiteral("Set Component Keyframes"));
    clear->setText(QStringLiteral("Clear Component Keyframes at Current Frame"));
    clear_track->setText(QStringLiteral("Clear Component Animation Tracks"));
    copy->setEnabled(false); paste->setEnabled(false);
  }
  connect(set, &QAction::triggered, this,[this] { runMenu(core::ComponentKeyCommand::set); });
  connect(clear, &QAction::triggered, this,[this] { runMenu(core::ComponentKeyCommand::clear_key); });
  connect(copy, &QAction::triggered, this,[this] { runMenu(core::ComponentKeyCommand::copy); });
  connect(paste, &QAction::triggered, this,[this] { runMenu(core::ComponentKeyCommand::paste); });
  connect(clear_track, &QAction::triggered, this,[this] { runMenu(core::ComponentKeyCommand::clear_track); });
  if(addresses.size()==1) if(const auto* track=editor_.session.document().find_container_animation_track(addresses.front().owner,addresses.front().property)) {
    const auto id=track->id; const bool enabled=track->enabled;
    auto* toggle=menu.addAction(enabled ? QStringLiteral("Disable Track") : QStringLiteral("Enable Track"));
    connect(toggle,&QAction::triggered,this,[this,id,enabled] {
      afterMenu([this,id,enabled] {
        if (before_command_) before_command_();
        refresh(); if(isEnabled()) apply(editor_.timeline.set_animation_track_enabled(id,!enabled));
      });
    });
  }
}

void AnimationKeyButton::afterMenu(std::function<void()> command) {
  ui::run_field_menu_command(bound_field_, this, std::move(command));
}

void AnimationKeyButton::runMenu(core::ComponentKeyCommand command, core::ColorHueRoute route) {
  afterMenu([this, command, route] { run(command, route); });
}

void AnimationKeyButton::apply(const core::ActionResult& result) {
  if (!result.ok) {
    if (failed_) failed_(QString::fromStdString(result.message));
    return;
  }
  refresh();
  if (changed_) changed_();
}

std::vector<core::AnimationPropertyAddress> AnimationKeyButton::graphTargets(
    const std::vector<core::AnimationPropertyAddress>& addresses) const {
  const auto& document=editor_.session.document();
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& address : addresses)
    if(auto host=core::graph_host_address(document,address,editor_.session.inspected_selection().ordered);
       host && std::ranges::find(result,*host)==result.end()) result.push_back(std::move(*host));
  return result;
}

bool AnimationKeyButton::linkedToMaster(const std::vector<core::AnimationPropertyAddress>& addresses) const {
  const auto& nodes = editor_.session.inspected_selection().view_nodes;
  return std::ranges::any_of(addresses, [&](const core::AnimationPropertyAddress& address) {
    return std::ranges::any_of(nodes, [&](const core::ViewNodeRef& node) { return node.path.back() == address.owner; });
  });
}

std::vector<core::AnimationPropertyAddress> AnimationKeyButton::shownTargets() const {
  auto result = targets();
  for (auto& address : result)
    address = core::view_animation_address(editor_.session.document(), editor_.session.inspected_selection(), address);
  return keyTargets(std::move(result));
}

std::vector<core::AnimationPropertyAddress> AnimationKeyButton::keyTargets(
    std::vector<core::AnimationPropertyAddress> addresses) const {
  // A color linked to a swatch animates through it: the field shows and keys the
  // swatch's track, shared by every use (objects linked to one swatch key it once).
  std::vector<core::AnimationPropertyAddress> result;
  for (auto& address : addresses) {
    if (auto swatch = core::swatch_animation_address(editor_.session.document(), address)) address = std::move(*swatch);
    if (std::ranges::find(result, address) == result.end()) result.push_back(std::move(address));
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> AnimationKeyButton::targets() const {
  if (addresses_) return addresses_();
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& owner : editor_.properties.animation_property_targets(property_)) result.push_back({owner,property_});
  return result;
}

void AnimationKeyButton::run(core::ComponentKeyCommand command, core::ColorHueRoute route) {
  if (before_command_) before_command_();
  if (const auto requested = targets(), keyed = keyTargets(requested); keyed != requested) {
    apply(editor_.timeline.component_animation_command(keyed, command, route));
    return;
  }
  // A mixed selection's key gestures skip the Solved Camera channels it shows solved (solved_camera_field.hpp).
  if (command != core::ComponentKeyCommand::copy) {
    auto kept = targets();
    if (const auto skipped = drop_solved_addresses(editor_, kept); !skipped.isEmpty()) {
      if (!kept.empty()) apply(editor_.timeline.component_animation_command(kept, command, route));
      if (failed_) failed_(skipped);
      return;
    }
  }
  if (addresses_) { apply(editor_.timeline.component_animation_command(targets(),command,route)); return; }
  switch (command) {
    case core::ComponentKeyCommand::set: apply(editor_.timeline.add_or_update_key(property_)); break;
    case core::ComponentKeyCommand::clear_key: apply(editor_.timeline.clear_key(property_)); break;
    case core::ComponentKeyCommand::clear_track: apply(editor_.timeline.clear_animation_tracks(property_)); break;
    case core::ComponentKeyCommand::copy: apply(editor_.timeline.copy_animation_track(property_)); break;
    case core::ComponentKeyCommand::paste: apply(editor_.timeline.paste_animation_track(property_)); break;
    case core::ComponentKeyCommand::hue_route: apply(editor_.timeline.set_color_animation_hue_route(property_,route)); break;
  }
}

}  // namespace vecto::ui::windows
