#include "advanced_effect_controls.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

std::optional<std::size_t> AdvancedEffectControls::selected_curve_point_index() const {
  if (!effect_ || effect_->type != core::EffectType::curves || !curve_editor_ ||
      curve_editor_->selected_point_ids().size() != 1) return std::nullopt;
  const auto& points = effect_->curves.channels[displayed_curve_channel_];
  const auto point = std::ranges::find(points, curve_editor_->selected_point_ids().front(),
                                     &core::SplineProfilePoint::id);
  if (point == points.end()) return std::nullopt;
  return static_cast<std::size_t>(point - points.begin());
}

std::vector<core::AnimationPropertyAddress> AdvancedEffectControls::curve_coordinate_addresses(bool input) const {
  std::vector<core::AnimationPropertyAddress> addresses;
  const auto index = selected_curve_point_index();
  if (!index) return addresses;
  const auto channel = displayed_curve_channel_;
  const auto count = effect_->curves.channels[channel].size();
  if (input && (*index == 0 || *index + 1 == count)) return addresses;
  for (const auto& target : effect_edit_ ? gesture_effects_ : selected_(core::EffectType::curves)) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!entries) return {};
    const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
    if (found == entries->end() || found->type != core::EffectType::curves) return {};
    const auto& points = found->curves.channels[channel];
    const auto mapped = core::corresponding_profile_index(*index, count, points.size());
    if (!mapped) return {};
    const auto target_index = *mapped;
    addresses.push_back({target.definition, core::effect_animation_property(target.effect,
        core::effect_curve_point_field(channel, points[target_index].id,
                                       input ? "position" : "value"))});
  }
  return addresses;
}

void AdvancedEffectControls::refresh_curve_point_fields() {
  if (!curve_input_ || !curve_output_) return;
  const QSignalBlocker input_block(curve_input_), output_block(curve_output_);
  curve_input_->setEnabled(false);
  curve_output_->setEnabled(false);
  const auto index = selected_curve_point_index();
  if (!index) {
    for (auto* field : {curve_input_, curve_output_}) {
      set_numeric_mixed(*field, true);
      field->setToolTip(QStringLiteral("Select exactly one curve point to edit Input and Output."));
    }
    return;
  }
  const auto& source = effect_->curves.channels[displayed_curve_channel_];
  const auto& point = source[*index];
  const bool endpoint = *index == 0 || *index + 1 == source.size();
  const auto entries = selected_intents();
  bool compatible = !entries.empty(), input_mixed = false, output_mixed = false;
  double low = 0.0, high = 1.0;
  for (const auto* entry : entries) {
    const auto& points = entry->curves.channels[displayed_curve_channel_];
    const auto mapped = core::corresponding_profile_index(*index, source.size(), points.size());
    if (entry->type != core::EffectType::curves || !mapped) {
      compatible = false; continue;
    }
    const auto target_index = *mapped;
    input_mixed |= points[target_index].position != point.position;
    output_mixed |= points[target_index].value != point.value;
    if (!endpoint) {
      low = std::max(low, points[target_index - 1].position + 0.001);
      high = std::min(high, points[target_index + 1].position - 0.001);
    }
  }
  curve_input_->setRange(low <= high ? low : 0.0, low <= high ? high : 1.0);
  set_numeric_mixed(*curve_input_, input_mixed,
                    input_mixed ? std::nullopt : std::optional{point.position});
  set_numeric_mixed(*curve_output_, output_mixed,
                    output_mixed ? std::nullopt : std::optional{point.value});
  for (bool input : {true, false}) {
    auto* field = input ? curve_input_ : curve_output_;
    const auto addresses = curve_coordinate_addresses(input);
    const bool editable = !addresses.empty() && std::ranges::all_of(addresses, [&](const auto& address) {
      return core::animation_component_editable(editor_.session.document(), address);
    });
    field->setEnabled(compatible && editable && !(input && (endpoint || low > high)) &&
                      !curve_editor_->gestureActive());
    field->setToolTip(!compatible
        ? QStringLiteral("Interior points need matching point counts; select an endpoint to edit these profiles together.")
        : input && endpoint ? QStringLiteral("Endpoint Input is pinned to 0 or 1.")
        : input && low > high ? QStringLiteral("Selected points have no common valid Input range.")
        : !editable ? QStringLiteral("This point coordinate is not currently editable.")
        : QStringLiteral("%1 of the selected point, normalized 0–1. Normal/fine/coarse scrub: "
                         "0.01 / 0.001 / 0.1. Reset uses 0.5 within valid bounds.")
              .arg(input ? QStringLiteral("Input") : QStringLiteral("Output")));
  }
}

void AdvancedEffectControls::edit_curve_coordinate(bool input, double value) {
  if (refreshing_ || !curve_editor_) return;
  auto* field = input ? curve_input_ : curve_output_;
  const auto index = selected_curve_point_index();
  if (!index || !field->isEnabled() || (curve_editor_->gestureActive()) || !begin_gesture()) return;
  curve_numeric_field_ = field;
  curve_coordinate_edit_ = core::EffectCurvePointCoordinate{
      effect_->curves.channels[displayed_curve_channel_][*index].id, input};
  const bool applied = curve_editor_->editSelectedPointCoordinate(input, value);
  curve_coordinate_edit_.reset();
  if (!applied) { cancel_gesture(); return; }
  // Keep the same graph and point identity throughout a numeric scrub. Do not
  // let a second input surface change its selection within this transaction.
  curve_editor_->setEnabled(false);
  set_numeric_mixed(*field, false, field->value());
  refresh_animation_keys();
  previewed_();
}

void AdvancedEffectControls::setup_curve_point_fields() {
  curve_point_row_ = new QWidget(curves_);
  auto* layout = new QHBoxLayout(curve_point_row_);
  layout->setContentsMargins(0, 0, 0, 0);
  curve_input_ = field("Input", "EffectCurvesInput", 0.0, 1.0, 0.5, 0.01, 3);
  curve_output_ = field("Output", "EffectCurvesOutput", 0.0, 1.0, 0.5, 0.01, 3);
  for (bool input : {true, false}) {
    auto* control = input ? curve_input_ : curve_output_;
    control->setScrubModifierSteps(0.001, 0.1);
    control->setAccessibleName(input ? QStringLiteral("Selected curve point Input")
                                    : QStringLiteral("Selected curve point Output"));
    const auto bound = animation_controls_.row(editor_, control,
        {.animatable = true, .addresses = [this, input] { return curve_coordinate_addresses(input); }},
        [this] { refresh_after_edit(); }, failed_, curve_point_row_);
    layout->addWidget(bound.widget);
    connect(control, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [this, input](double value) { edit_curve_coordinate(input, value); });
    control->setEditingCanceledCallback([this] { cancel_gesture(); });
    connect(control, &QDoubleSpinBox::editingFinished, this, [this] { commit_gesture(); });
  }
  curve_point_row_->hide();
}

void AdvancedEffectControls::setup_expanded_curve_view(QVBoxLayout* color_layout) {
  curve_window_link_ = new QPushButton(QStringLiteral("Show Curves Editor"), color_);
  curve_window_link_->setObjectName(QStringLiteral("ShowExpandedCurvesEditor"));
  curve_window_link_->setAccessibleName(QStringLiteral("Show expanded Curves editor"));
  curve_window_link_->setToolTip(QStringLiteral("The Curves controls are open in a resizable window."));
  color_layout->addWidget(curve_window_link_);
  curve_window_link_->hide();
  connect(curve_window_link_, &QPushButton::clicked, this, [this] {
    if (!curve_window_ || !curve_expanded_open_) return;
    curve_window_->show(); curve_window_->raise(); curve_window_->activateWindow();
  });
}

bool AdvancedEffectControls::cancel_curve_view_edit() {
  if (curve_compare_button_ && curve_compare_button_->previewActive()) {
    curve_compare_button_->cancelPreview(); return true;
  }
  if (curve_editor_ && curve_editor_->gestureActive()) return curve_editor_->cancelGesture();
  if (curve_numeric_field_ && effect_edit_) {
    curve_numeric_field_->cancelEditing();
    return true;
  }
  return false;
}

void AdvancedEffectControls::dock_curve_view() {
  if (!curve_expanded_open_) return;
  cancel_curve_view_edit();
  curve_expanded_open_ = false;
  curve_window_->layout()->removeWidget(curves_);
  auto* layout = static_cast<QVBoxLayout*>(color_->layout());
  curves_->setParent(color_);
  layout->insertWidget(layout->indexOf(curve_window_link_), curves_);
  curve_window_link_->hide();
  curve_view_button_->setText(QStringLiteral("Expand"));
  curve_view_button_->setAccessibleName(QStringLiteral("Expand Curves editor"));
  curve_view_button_->setToolTip(QStringLiteral("Open this same editor in a resizable window."));
  if (curve_editor_) curve_editor_->setMinimumHeight(190);
  curves_->setVisible(effect_ && effect_->type == core::EffectType::curves);
  if (curves_->isVisible()) curve_view_button_->setFocus(Qt::OtherFocusReason);
}

void AdvancedEffectControls::toggle_curve_view() {
  if (curve_expanded_open_) { curve_window_->close(); return; }
  if (editor_.session.transaction_active() || !effect_ || effect_->type != core::EffectType::curves) return;
  if (!curve_window_) {
    curve_window_ = new ExpandedCurveWindow([this] { return cancel_curve_view_edit(); },
                                           [this] { dock_curve_view(); }, this);
  }
  curve_expanded_open_ = true;
  color_->layout()->removeWidget(curves_);
  curves_->setParent(curve_window_);
  static_cast<QVBoxLayout*>(curve_window_->layout())->addWidget(curves_, 1);
  curve_window_link_->show();
  curve_view_button_->setText(QStringLiteral("Dock"));
  curve_view_button_->setAccessibleName(QStringLiteral("Dock Curves editor"));
  curve_view_button_->setToolTip(QStringLiteral("Return these controls to Attributes without changing the correction."));
  if (curve_editor_) curve_editor_->setMinimumHeight(260);
  curves_->show();
  curve_window_->show(); curve_window_->raise(); curve_window_->activateWindow();
  if (curve_editor_) curve_editor_->setFocus(Qt::OtherFocusReason);
}

void AdvancedEffectControls::setup_echo(QVBoxLayout* root) {
  echo_ = new QWidget(this);
  auto* layout = new QVBoxLayout(echo_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setAlignment(Qt::AlignTop);
  echo_content_ = new QComboBox(echo_);
  echo_content_->setObjectName("EffectEchoContent");
  echo_content_->setAccessibleName("Echo content");
  echo_content_->addItems({QStringLiteral("Fill only"), QStringLiteral("Stroke only"),
                            QStringLiteral("Fill and Stroke")});
  layout->addWidget(keyed(echo_content_, "echo_content", QStringLiteral("Echo content")));
  bind_default(echo_content_, &core::EffectProperties::echo_content, core::EchoContent::fill_and_stroke);
  connect(echo_content_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    core::EffectProperties p; p.echo_content = static_cast<core::EchoContent>(index);
    apply_once(p, "Set Echo Content");
  });
  echo_mode_ = new QComboBox(echo_);
  echo_mode_->setObjectName("EffectEchoMode");
  echo_mode_->setAccessibleName("Echo by");
  echo_mode_->addItems({QStringLiteral("Time"), QStringLiteral("Distance traveled")});
  layout->addWidget(keyed(echo_mode_, "echo_distance_mode", QStringLiteral("Echo by")));
  echo_interval_ = field("Interval (frames)", "EffectEchoInterval", .01, 10000, 1, .1);
  echo_copies_ = field("Copies", "EffectEchoCopies", 0, 128, 8, 1, 0);
  echo_spacing_ = field("Spacing (px)", "EffectEchoSpacing", .1, 1.0e6, 20, 1);
  echo_max_distance_ = field("Max distance (px)", "EffectEchoMaxDistance", 0, 1.0e6, 200, 1);
  echo_time_ = new QWidget(echo_);
  auto* time = new QVBoxLayout(echo_time_); time->setContentsMargins(0, 0, 0, 0);
  time->addWidget(keyed(echo_interval_, "echo_interval"));
  time->addWidget(keyed(echo_copies_, "echo_copies"));
  layout->addWidget(echo_time_);
  echo_distance_ = new QWidget(echo_);
  auto* distance = new QVBoxLayout(echo_distance_); distance->setContentsMargins(0, 0, 0, 0);
  distance->addWidget(keyed(echo_spacing_, "echo_spacing"));
  distance->addWidget(keyed(echo_max_distance_, "echo_max_distance"));
  layout->addWidget(echo_distance_);
  echo_on_top_ = new MixedStateCheckBox(QStringLiteral("New copies on top"), echo_);
  echo_on_top_->setObjectName("EffectEchoOnTop");
  echo_on_top_->setAccessibleName("New copies on top");
  layout->addWidget(keyed(echo_on_top_, "echo_on_top"));
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Profiles"), echo_));
  echo_curves_ = new QTabWidget(echo_);
  echo_curves_->setObjectName("EffectEchoCurveTabs");
  echo_curves_->setAccessibleName("Echo F-curves");
  echo_curves_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
  layout->addWidget(echo_curves_);
  auto* reset = new QToolButton(echo_);
  reset->setText(QStringLiteral("Reset Channel"));
  reset->setObjectName("ResetEchoCurveChannel");
  reset->setAccessibleName(QStringLiteral("Reset Echo curve channel"));
  reset->setFocusPolicy(Qt::StrongFocus);
  reset->setToolTip(QStringLiteral("Restore this channel across selected Echo effects, including different point counts. Animated points cannot be removed."));
  layout->addWidget(reset, 0, Qt::AlignLeft);
  connect(reset, &QToolButton::clicked, this, [this] {
    const auto channel = echo_curves_->currentIndex();
    if (refreshing_ || !effect_ || effect_->type != core::EffectType::echo || channel < 0 || channel >= 3) return;
    if (auto* curve = echo_editors_[static_cast<std::size_t>(channel)]) curve->editValue(curve->defaultValue());
  });
  root->addWidget(echo_);
  bind_default(echo_mode_, &core::EffectProperties::echo_distance_mode, false);
  bind_default(echo_on_top_, &core::EffectProperties::echo_on_top, false);
  connect(echo_mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    core::EffectProperties p; p.echo_distance_mode = index == 1;
    apply_once(p, "Set Echo Mode"); refresh_after_edit();
  });
  connect(echo_on_top_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    core::EffectProperties p; p.echo_on_top = value;
    apply_once(p, "Set Echo Layering");
  });
}

bool AdvancedEffectControls::echo_curve_gesture() const {
  return std::ranges::any_of(echo_editors_, [](auto* curve) {
    return curve && curve->gestureActive();
  });
}

std::vector<core::AnimationPropertyAddress> AdvancedEffectControls::echo_point_addresses(
    const std::vector<core::EffectSelection>& targets,const core::Uuid& source,
    std::size_t channel,SplineProfileEditor* curve) const {
  std::vector<core::AnimationPropertyAddress> result;
  if(!curve->isEnabled()) return result;
  const auto find=[&](const core::EffectSelection& target) {
    const auto address=core::effect_animation_property(target.effect,"echo.");
    auto field=std::string_view(address);
    return core::effect_animation_target(editor_.session.document(),target.definition,field);
  };
  const auto primary=std::ranges::find(targets,source,&core::EffectSelection::effect);
  const auto* effect=primary==targets.end() ? nullptr : find(*primary);
  if(!effect) return result;
  const auto& points=effect->echo_profiles[channel];
  for(const auto& id:curve->selected_point_ids()) {
    const auto point=std::ranges::find(points,id,&core::SplineProfilePoint::id);
    if(point==points.end()) continue;
    const auto index=static_cast<std::size_t>(point-points.begin());
    for(const auto& target:targets) {
      const auto* other=find(target);
      if(!other) return {};
      const auto& profile=other->echo_profiles[channel];
      const auto corresponding=core::corresponding_profile_index(index,points.size(),profile.size());
      if(!corresponding) return {};
      const auto mapped=*corresponding;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,mapped,profile.size())) result.push_back({target.definition,core::effect_animation_property(target.effect,core::effect_echo_point_field(channel,profile[mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}

void AdvancedEffectControls::refresh_echo_curve(SplineProfileEditor* curve,std::size_t channel) {
  curve->setProfile(effect_->echo_profiles[channel]);
  const auto entries=selected_intents();
  const bool compatible=!entries.empty() && std::ranges::all_of(entries,[&](auto* e) {
    return e->echo_profiles[channel].size()>=2;
  });
  const bool endpoints_only=std::ranges::any_of(entries,[&](auto* e) {
    return e->echo_profiles[channel].size()!=effect_->echo_profiles[channel].size();
  });
  curve->setEnabled(compatible);
  auto shared_count=effect_->echo_profiles[channel].size();
  for(const auto* entry:entries) shared_count=std::min(shared_count,entry->echo_profiles[channel].size());
  curve->setCorrespondingPointCount(shared_count,endpoints_only);
  curve->setProperty("vectoMixed",std::ranges::any_of(entries,[&](auto* e) {
    return !same_curve_shape(e->echo_profiles[channel],effect_->echo_profiles[channel]);
  }));
  curve->setToolTip(endpoints_only ? QStringLiteral("Different point counts: endpoints and shared interior ordinals edit/key together; unmatched points stay owner-local. Reset cannot remove animated points.") : QString{});
}

void AdvancedEffectControls::refresh_echo() {
  const bool active = effect_ && effect_->type == core::EffectType::echo;
  echo_->setVisible(active);
  if (!active) { echo_refresh_.reset(); clear_echo_curves(); return; }
  echo_interval_->setValue(effect_->echo_interval);
  echo_copies_->setValue(effect_->echo_copies);
  echo_spacing_->setValue(effect_->echo_spacing);
  echo_max_distance_->setValue(effect_->echo_max_distance);
  echo_on_top_->setChecked(effect_->echo_on_top);
  const auto entries = selected_intents();
  const bool content_mixed = std::ranges::any_of(entries, [&](auto* e) {
    return e->echo_content != effect_->echo_content;
  });
  set_combo_mixed(*echo_content_, content_mixed, static_cast<int>(effect_->echo_content),
                  QStringLiteral("Multiple Echo content modes"));
  const bool mixed = std::ranges::any_of(entries, [&](auto* e) {
    return e->echo_distance_mode != effect_->echo_distance_mode;
  });
  set_combo_mixed(*echo_mode_, mixed, effect_->echo_distance_mode ? 1 : 0,
                  QStringLiteral("Multiple Echo modes"));
  echo_time_->setVisible(mixed || !effect_->echo_distance_mode);
  echo_distance_->setVisible(mixed || effect_->echo_distance_mode);
  show_mixed(*echo_interval_, [](const auto& e) { return e.echo_interval; });
  show_mixed(*echo_copies_, [](const auto& e) { return e.echo_copies; });
  show_mixed(*echo_spacing_, [](const auto& e) { return e.echo_spacing; });
  show_mixed(*echo_max_distance_, [](const auto& e) { return e.echo_max_distance; });
  show_mixed(*echo_on_top_, [](const auto& e) { return e.echo_on_top; });
  const std::array<const char*, 3> labels{"Opacity decay", "Hue change (degrees)", "Scale"};
  const auto targets = selected_(core::EffectType::echo);
  const auto source = effect_->id;
  std::vector<std::string> structure{source.text()};
  for (const auto& target : targets) {
    structure.push_back(target.definition.text()); structure.push_back(target.effect.text());
  }
  if (echo_refresh_.update(editor_, {}, std::move(structure), true)) return;
  const int selected_tab = std::max(0, echo_curves_->currentIndex());
  clear_echo_curves();
  for (std::size_t channel = 0; channel < 3; ++channel) {
    auto* page = new QWidget(echo_curves_);
    auto* page_layout = new QVBoxLayout(page);
    page_layout->setContentsMargins(4, 4, 4, 4);
    page_layout->setAlignment(Qt::AlignTop);
    const double low = channel == 1 ? -180 : 0;
    const double high = channel == 1 ? 180 : channel == 2 ? 2 : 1;
    auto* curve = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::effect,
        source, std::string("Echo ") + labels[channel], effect_->echo_profiles[channel], low, high, {},
        [this](std::vector<core::Uuid>) { refresh_animation_keys(); }, [this] { refresh_after_edit(); },
        [this] { refresh_animation_keys(); previewed_(); }, failed_, page,
        [this, channel, targets, source](const std::vector<core::SplineProfilePoint>& profile, bool) {
          core::EffectProperties p;
          p.echo_profile = core::EchoProfileProperties{channel, source, profile};
          const auto result = editor_.effects.set_effect_properties(targets, p, "Edit Echo Curve");
          if (result.ok) sync_local(targets);
          return result;
        });
    curve->setWholeProfileApplyCallback([this,channel,targets,source](const auto& profile,bool) {
      core::EffectProperties p;
      p.echo_profile=core::EchoProfileProperties{channel,source,profile,true};
      const auto result=editor_.effects.set_effect_properties(targets,p,"Reset Echo Curve");
      if(result.ok) sync_local(targets);
      return result;
    });
    const double first = channel == 1 ? 0 : 1;
    const double last = channel == 2 ? 1 : 0;
    curve->setDefaultValue(linear_profile_default(first, last));
    curve->setObjectName(QStringLiteral("EffectEchoCurve%1").arg(static_cast<int>(channel)));
    echo_refresh_.bind_sampled([this,curve,channel] { refresh_echo_curve(curve,channel); });
    refresh_echo_curve(curve,channel);
    animation_controls_.leading(editor_,curve,{.animatable=true,
        .label=QStringLiteral("Echo %1 points").arg(QString::fromLatin1(labels[channel])),
        .addresses=[this,targets,source,channel,curve] { return echo_point_addresses(targets,source,channel,curve); },
        .compound=true},[this] { refresh_after_edit(); },failed_,curve);
    page_layout->addWidget(curve);
    const std::array<const char*, 3> tabs{"Opacity", "Hue", "Scale"};
    echo_curves_->addTab(page, QString::fromLatin1(tabs[channel]));
    echo_editors_[channel] = curve;
  }
  echo_curves_->setCurrentIndex(std::min(selected_tab, 2));
}

void AdvancedEffectControls::clear_echo_curves() {
  while (echo_curves_->count() > 0) {
    auto* page = echo_curves_->widget(0); echo_curves_->removeTab(0);
    page->hide(); page->deleteLater();
  }
  echo_editors_.fill(nullptr);
}

void AdvancedEffectControls::setup_effect_fields(QVBoxLayout* root) {
  common_controls_ = new QWidget(this);
  common_controls_->setObjectName(QStringLiteral("EffectCompositingControls"));
  auto* common = new QHBoxLayout(common_controls_);
  common->setContentsMargins(0, 0, 0, 0);
  common->setSpacing(5);
  effect_opacity_ = field("Opacity", "EffectOpacityField", 0, 100, 100, 1);
  effect_opacity_->setSuffix(QStringLiteral("%"));
  common->addWidget(keyed(effect_opacity_, "opacity"), 1);
  root->addWidget(common_controls_);
  bind_default(effect_opacity_, &core::EffectProperties::opacity, 1.0);
  // The FX Baker replaces these compositing rows with its storage controls.
  fx_baker_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::fx_baker;},
      [this](QWidget* parent){return new FxBakerEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  effect_fields_ = new AssignmentControls(editor_, AssignmentControls::Mode::fields, changed_, failed_, this, previewed_, [this] {
    core::SelectionState selection;
    if (effect_) {
      selection.primary = effect_->id; selection.ordered.push_back(effect_->id);
      for (const auto& target : selected_(core::EffectType::unknown))
        if (target.effect != effect_->id)
          if (const auto* entries = editor_.session.document().effects.effect_entries(target.definition, target.effect))
            for (const auto& entry : *entries) if (entry.id == target.effect && !core::effect_field_targets(entry).empty())
              selection.ordered.push_back(target.effect);
    }
    return selection;
  });
  effect_fields_->setObjectName(QStringLiteral("EffectFields"));
  effect_fields_->setStyleSheet(standard_scrollbar_theme());
  effect_fields_->hide(); // Hosted as a peer Attributes tab, never inline FX content.
}

void AdvancedEffectControls::refresh_effect_fields() {
  // A stored frame replaces the stack; it has no strength of its own. Merge shows its
  // opacity as Blend on its Merge tab.
  effect_opacity_->setVisible(effect_.has_value() && effect_->type != core::EffectType::fx_baker &&
                              effect_->type != core::EffectType::merge && effect_->type != core::EffectType::fx_repeat &&
                              effect_->type != core::EffectType::fx_switch &&
                              effect_->type != core::EffectType::combine_channels);
  bool mixed = false;
  if (effect_) {
    for (const auto& target : selected_(core::EffectType::unknown))
      if (const auto* values = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect))
        for (const auto& value : *values) if (value.id == target.effect)
          mixed |= value.opacity != effect_->opacity;
    const QSignalBlocker block(effect_opacity_);
    set_numeric_mixed(*effect_opacity_, mixed, effect_->opacity * 100);
  }
  effect_fields_->refresh();
}

void AdvancedEffectControls::setup_fragment_shift(QVBoxLayout* root) {
  fragment_shift_ = new QWidget(this);
  fragment_shift_->setObjectName(QStringLiteral("FragmentShiftEffectControls"));
  auto* layout = new QVBoxLayout(fragment_shift_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  fragment_shift_mode_ = new QComboBox(fragment_shift_);
  fragment_shift_mode_->setObjectName(QStringLiteral("fragment_shift.mode"));
  fragment_shift_mode_->setAccessibleName(QStringLiteral("Fragment Mode"));
  for (auto label : core::fragment_shift_mode_labels)
    fragment_shift_mode_->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  fragment_shift_mode_->setToolTip(QStringLiteral(
      "Shuffle exchanges fragments. Flow carries neighboring pieces together. Scatter opens gaps. "
      "Cluster orders fragments by color. Collapse gathers them into concentrated regions."));
  const auto mode = [this](core::FragmentShiftMode value) {
    core::EffectProperties edit; edit.fragment_shift.emplace().mode = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Fragment Mode"); if (alive) refresh_fragment_shift();
  };
  bind_property_default(fragment_shift_mode_, core::FragmentShiftSettings{}.mode, mode);
  connect(fragment_shift_mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, mode](int index) {
    if (!refreshing_ && index >= 0) mode(core::FragmentShiftMode(index));
  });
  layout->addWidget(keyed(fragment_shift_mode_, "fragment_shift.mode", QStringLiteral("Fragment Mode")));
#define NUMBER(MEMBER, LABEL, LOW, HIGH, STEP, SCALE, DECIMALS, HELP) \
  layout->addWidget(fragment_shift_number(#MEMBER, LABEL, &core::FragmentShiftSettings::MEMBER, \
      &core::FragmentShiftPatch::MEMBER, LOW, HIGH, STEP, SCALE, DECIMALS, HELP))
  NUMBER(breakup, "Breakup", 0, 1, 1, 100, 2,
      "Small image-aware fragments move first; larger groups follow. Zero preserves their arrangement; Reveal can still unfold them.");
  NUMBER(scale, "Fragment Size", .001, 1, 1, 100, 2,
      "Largest moving structure, as a percentage of the incoming image's shorter side. Smaller values limit movement to fine fragments.");
  NUMBER(reveal, "Reveal", 0, 1, 1, 100, 2,
      "Slide full-size pieces in from their cell edges, clipping the contents without shrinking them. 0% is hidden; 100% is fully revealed. Fields sample each fragment's source center. Enable Directional to choose the unfolding direction.");
  NUMBER(displacement, "Displacement", 0, 1, 1, 100, 2,
      "How far fragments travel within their parent regions. Zero stops breakup travel; Reveal can still unfold the pieces. Material stays within the incoming image bounds.");
  NUMBER(grouping, "Grouping", 0, 1, 1, 100, 2,
      "0% lets pieces move and unfold independently. Higher values gather neighboring pieces into parent groups with shared motion, unfolding direction and timing. Fields sample each source fragment's center.");
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Preservation"), fragment_shift_));
  NUMBER(detail_preservation, "Detail Preservation", 0, 1, 1, 100, 2,
      "Delays independent movement inside fragments, retaining their fine texture for longer.");
  NUMBER(structure_preservation, "Structure Preservation", 0, 1, 1, 100, 2,
      "Restrains large groups and fragments near strong image boundaries while allowing finer regions to move.");
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Direction / Randomness"), fragment_shift_));
  fragment_shift_directional_ = new MixedStateCheckBox(QStringLiteral("Directional"), fragment_shift_);
  fragment_shift_directional_->setObjectName(QStringLiteral("fragment_shift.directional"));
  fragment_shift_directional_->setToolTip(QStringLiteral("Favor the Direction angle. Off allows travel in every direction."));
  const auto directional = [this](bool value) {
    core::EffectProperties edit; edit.fragment_shift.emplace().directional = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Directional Fragment Shift"); if (alive) refresh_fragment_shift();
  };
  bind_property_default(fragment_shift_directional_, false, directional);
  connect(fragment_shift_directional_, &QCheckBox::clicked, this, [this, directional](bool value) {
    if (!refreshing_) directional(value);
  });
  layout->addWidget(keyed(fragment_shift_directional_, "fragment_shift.directional"));
  NUMBER(direction, "Direction", -3600, 3600, 1, 1, 2,
      "Preferred travel angle in degrees when Directional is enabled. Fields can steer fragments locally.");
  NUMBER(randomness, "Randomness", 0, 1, 1, 100, 2,
      "Blend orderly movement with seeded, irregular fragment destinations. Source colors are retained.");
  NUMBER(seed, "Seed", 0, 2147483647, 1, 1, 0,
      "Repeatable fragment layout and motion. Seed keys use Step; animate Evolution for continuous movement.");
  NUMBER(evolution, "Evolution", -100000, 100000, .05, 1, 3,
      "Follow smooth, seeded Perlin-noise paths with changing speed and direction. Randomness adds independent wandering; Flow keeps neighboring paths coherent. Fragment identities stay stable.");
#undef NUMBER
  root->addWidget(fragment_shift_);
}

void AdvancedEffectControls::refresh_fragment_shift() {
  const bool visible = effect_ && effect_->type == core::EffectType::fragment_shift;
  fragment_shift_->setVisible(visible); if (!visible) return;
  const auto entries = selected_intents();
  const auto mode = entries.empty() ? effect_->fragment_shift.mode : entries.front()->fragment_shift.mode;
  const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->fragment_shift.mode != mode; });
  set_combo_mixed(*fragment_shift_mode_, mixed, int(mode));
  show_mixed(*fragment_shift_directional_, [](const auto& e) { return e.fragment_shift.directional; });
  for (const auto& number : fragment_shift_numbers_) show_mixed(*number.control, number.read);
  refresh_animation_keys();
}

void AdvancedEffectControls::setup_kaleidoscope(QVBoxLayout* root) {
  kaleidoscope_=new QWidget(this); kaleidoscope_->setObjectName(QStringLiteral("KaleidoscopeEffectControls"));
  auto* layout=new QGridLayout(kaleidoscope_); layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  QStringList patterns;
  for (auto label:core::kaleidoscope_pattern_labels) patterns.push_back(QString::fromUtf8(label.data(),qsizetype(label.size())));
  layout->addWidget(kaleidoscope_enum("pattern","Pattern",&core::KaleidoscopeSettings::pattern,
      &core::KaleidoscopePatch::pattern,patterns),0,0,1,2);
  layout->addWidget(kaleidoscope_enum("mirroring","Mirroring",&core::KaleidoscopeSettings::mirroring,
      &core::KaleidoscopePatch::mirroring,{QStringLiteral("Mirror"),QStringLiteral("Repeat")}),1,0,1,2);
#define NUMBER(MEMBER,LABEL,LOW,HIGH,STEP,SCALE,DECIMALS) kaleidoscope_number(#MEMBER,LABEL, &core::KaleidoscopeSettings::MEMBER,&core::KaleidoscopePatch::MEMBER,LOW,HIGH,STEP,SCALE,DECIMALS)
  kaleidoscope_axes_row_=NUMBER(axes,"Axes",1,16,1,1,0);
  layout->addWidget(kaleidoscope_axes_row_,2,0);
  layout->addWidget(NUMBER(angle,"Axis Angle",-3600,3600,1,1,2),2,1);
  kaleidoscope_size_row_=NUMBER(pattern_size,"Pattern Size",.001,1.e6,1,1,3);
  layout->addWidget(kaleidoscope_size_row_,3,0,1,2);
  layout->addWidget(NUMBER(center_x,"Center X",-1.e6,1.e6,1,1,2),4,0);
  layout->addWidget(NUMBER(center_y,"Center Y",-1.e6,1.e6,1,1,2),4,1);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Source"),kaleidoscope_),5,0,1,2);
  layout->addWidget(NUMBER(source_x,"Source Offset X",-1.e6,1.e6,1,1,2),6,0);
  layout->addWidget(NUMBER(source_y,"Source Offset Y",-1.e6,1.e6,1,1,2),6,1);
  layout->addWidget(NUMBER(source_rotation,"Source Rotation",-3600,3600,1,1,2),7,0);
  layout->addWidget(NUMBER(source_scale,"Source Zoom %",.001,100,1,100,1),7,1);
#undef NUMBER
  layout->addWidget(kaleidoscope_enum("edge","Edge Sampling",&core::KaleidoscopeSettings::edge,
      &core::KaleidoscopePatch::edge,{QStringLiteral("Mirror"),QStringLiteral("Repeat"),QStringLiteral("Clamp"),QStringLiteral("Transparent")}),8,0,1,2);
  root->addWidget(kaleidoscope_);
}

void AdvancedEffectControls::refresh_kaleidoscope() {
  const bool visible=effect_ && effect_->type==core::EffectType::kaleidoscope;
  kaleidoscope_->setVisible(visible); if (!visible) return;
  for (const auto& refresh:kaleidoscope_enum_refresh_) refresh();
  for (const auto& number:kaleidoscope_numbers_) show_mixed(*number.control,number.read);
  const auto entries=selected_intents();
  const bool mixed=std::ranges::any_of(entries,[&](const auto* e) {return e->kaleidoscope.pattern!=effect_->kaleidoscope.pattern;});
  kaleidoscope_axes_row_->setVisible(mixed || core::kaleidoscope_uses_axes(effect_->kaleidoscope.pattern));
  kaleidoscope_size_row_->setVisible(mixed || core::kaleidoscope_uses_size(effect_->kaleidoscope.pattern));
  refresh_animation_keys();
}

void AdvancedEffectControls::setup_levels(QVBoxLayout* color_layout) {
  levels_ = new QWidget(color_);
  auto* layout = new QVBoxLayout(levels_); layout->setContentsMargins(0, 0, 0, 0);
  levels_channel_ = new QTabBar(levels_);
  levels_channel_->setObjectName("EffectLevelsChannel");
  levels_channel_->setAccessibleName(QStringLiteral("Editable Levels channel"));
  levels_channel_->setExpanding(true); levels_channel_->setDrawBase(false);
  levels_channel_->setElideMode(Qt::ElideNone); levels_channel_->setFocusPolicy(Qt::StrongFocus);
  for (const auto& label : {"Master RGB", "Red", "Green", "Blue", "Alpha"}) levels_channel_->addTab(label);
  for (int i = 0; i < levels_channel_->count(); ++i) levels_channel_->setTabTextColor(i, curve_channel_color(i));
  layout->addWidget(levels_channel_);
  levels_black_ = field("Black", "EffectLevelsInputBlack", 0, 100, 0, .5);
  levels_white_ = field("White", "EffectLevelsInputWhite", 0, 100, 100, .5);
  levels_gamma_ = field("Midtone Gamma", "EffectLevelsGamma", .01, 10, 1, .01, 3);
  levels_output_black_ = field("Black", "EffectLevelsOutputBlack", 0, 100, 0, .5);
  levels_output_white_ = field("White", "EffectLevelsOutputWhite", 0, 100, 100, .5);
  levels_black_->setAccessibleName("Input Black"); levels_white_->setAccessibleName("Input White");
  levels_black_->setToolTip(QStringLiteral("Playback bounds Input Black below the sampled Input White"));
  levels_output_black_->setAccessibleName("Output Black"); levels_output_white_->setAccessibleName("Output White");
  for (auto* field : {levels_black_, levels_white_, levels_output_black_, levels_output_white_}) field->setSuffix("%");
  levels_input_range_ = new LevelsRangeEditor({levels_black_, levels_gamma_, levels_white_}, true, levels_);
  levels_output_range_ = new LevelsRangeEditor({levels_output_black_, levels_output_white_}, false, levels_);
  levels_histogram_ = new HistogramControls(
      [this] { return std::pair{editor_.timeline.current_frame(), editor_.frame.scene().generation}; },
      [this] { previewed_(); },
      [this](HistogramPresentation view) { levels_input_range_->setHistogram(std::move(view)); }, levels_, "EffectLevelsHistogram");
  layout->addWidget(levels_histogram_);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Input Levels"), levels_));
  layout->addWidget(levels_input_range_);
  auto* input = new QGridLayout;
  input->addWidget(keyed(levels_black_, "levels.input_black"), 0, 0);
  input->addWidget(keyed(levels_white_, "levels.input_white"), 0, 1);
  input->addWidget(keyed(levels_gamma_, "levels.gamma"), 1, 0, 1, 2);
  layout->addLayout(input);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Output Levels"), levels_));
  layout->addWidget(levels_output_range_);
  auto* output = new QHBoxLayout;
  output->addWidget(keyed(levels_output_black_, "levels.output_black"));
  output->addWidget(keyed(levels_output_white_, "levels.output_white"));
  layout->addLayout(output);
  const std::array<const char*, 5> names{"input_black", "gamma", "input_white", "output_black", "output_white"};
  const std::array fields{levels_black_, levels_gamma_, levels_white_, levels_output_black_, levels_output_white_};
  for (std::size_t i = 0; i < fields.size(); ++i) {
    auto* handle = i < 3 ? levels_input_range_->handles()[i] : levels_output_range_->handles()[i-3];
    animation_controls_.leading(editor_, handle, {.animatable=true, .addresses=[this, name=names[i]] {
      std::vector<core::AnimationPropertyAddress> addresses;
      for (const auto& target : selected_(core::EffectType::levels)) addresses.push_back({target.definition,
          core::effect_animation_property(target.effect, core::effect_levels_field(levels_channel_->currentIndex(), name))});
      return addresses;
    }}, changed_, failed_, this);
    bind_property_reset(handle, [field=fields[i]] { field->resetToDefault(); });
  }
  auto* footer = new QHBoxLayout;
  for (bool all : {false, true}) {
    auto* reset = new QPushButton(all ? "Reset All Levels" : "Reset Channel", levels_);
    reset->setObjectName(all ? "ResetAllLevels" : "ResetLevelsChannel"); footer->addWidget(reset);
    connect(reset, &QPushButton::clicked, this, [this, all] { reset_levels(all); });
  }
  footer->addStretch(1);
  layout->addLayout(footer); color_layout->addWidget(levels_);
  connect(levels_channel_, &QTabBar::currentChanged, this, [this] {
    if (refreshing_) return;
    levels_input_range_->cancelGesture(); levels_output_range_->cancelGesture();
    refresh_levels(); apply_mixed_state(); refresh_levels_presentation();
  });
}

void AdvancedEffectControls::refresh_levels_presentation() {
  if (!effect_ || effect_->type != core::EffectType::levels) return;
  levels_input_range_->refresh(); levels_output_range_->refresh();
  refresh_effect_histogram(levels_histogram_, core::EffectType::levels, levels_channel_->currentIndex(), "Levels");
}

void AdvancedEffectControls::reset_levels(bool all) {
  if (!effect_ || effect_->type != core::EffectType::levels) return;
  if (editor_.session.transaction_active()) { failed_(QStringLiteral("Finish the active edit before resetting Levels")); return; }
  core::EffectProperties properties;
  if (all) properties.levels = core::EffectLevelsSettings{};
  else {
    auto& channel = properties.levels_channel.emplace();
    channel.channel = static_cast<core::EffectColorChannel>(levels_channel_->currentIndex());
    channel.input_black = 0; channel.input_white = 1; channel.gamma = 1;
    channel.output_black = 0; channel.output_white = 1;
  }
  const auto result = editor_.effects.set_effect_properties(selected_(core::EffectType::levels), properties,
      all ? "Reset All Levels" : "Reset Levels Channel");
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
  refresh_after_edit();
}

}  // namespace vecto::ui::windows
