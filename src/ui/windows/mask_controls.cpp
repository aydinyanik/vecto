#include "mask_controls.hpp"
#include "fx_source_picker.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "menu_button.hpp"

namespace vecto::ui::windows {

MaskControls::MaskControls(core::EditorServices& editor, SelectionProvider selected, std::function<void()> changed,
    std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent, bool mask_input)
  : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)), mask_input_(mask_input) {
  setObjectName(mask_input ? "MaskInputControls" : "MaskControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  if (mask_input) defaults_.placement = core::MaskPlacement::contribution;
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0,0,0,0);
  layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  if (!mask_input) {
    reference(true);
    combo("Source stage", "stage", &S::stage, &P::stage, {"Pre-FX appearance", "Final output"});
  }
  using I = core::MaskInterpretation;
  combo("Interpretation", "interpretation", &S::interpretation, &P::interpretation,
        {"Alpha", "Luminance", "Red", "Green", "Blue"}, std::vector<I>{I::alpha, I::luminance, I::red, I::green, I::blue});
  if (!mask_input) {
    target_categories();
    target_row_ = reference(false);
  }
  placement_row_ = combo("Placement", "placement", &S::placement, &P::placement,
      mask_input ? QStringList{"Output", "Input", "Contribution (default)", "Light Rays occluder"}
                 : QStringList{"Output (default)", "Input", "Contribution", "Light Rays occluder"});
  combo("Combine", "operation", &S::operation, &P::operation, {"Intersect", "Add / Union", "Subtract", "Difference"});
  number("Strength", "strength", &S::strength, &P::strength, 0, 1, 100);
  number("Feather", "feather", &S::feather, &P::feather, 0, 10000, 1);
  auto* invert = new MixedStateCheckBox("Invert", this, false);
  invert->setObjectName("mask.invert"); bind(invert, "mask.invert"); layout_->addWidget(invert);
  updates_.push_back([invert](const Entries& entries) {
    const auto value = entries.front().entry.mask.invert;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.entry.mask.invert != value; });
    const QSignalBlocker blocker(invert); invert->setCheckState(mixed ? Qt::PartiallyChecked : value ? Qt::Checked : Qt::Unchecked);
  });
  connect(invert, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (!refreshing_ && state != Qt::PartiallyChecked) apply({.mask = P{.invert = state == Qt::Checked}});
  });
  // Premultiplied content (PASS-001): coverage replaces alpha and keeps the stored color.
  auto* premultiplied = new MixedStateCheckBox("Premultiplied content", this, false);
  premultiplied->setObjectName("mask.premultiplied");
  bind(premultiplied, "mask.premultiplied");
  layout_->addWidget(premultiplied);
  updates_.push_back([premultiplied](const Entries& entries) {
    const auto value = entries.front().entry.mask.premultiplied;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.entry.mask.premultiplied != value;
    });
    const QSignalBlocker blocker(premultiplied);
    premultiplied->setCheckState(mixed ? Qt::PartiallyChecked : value ? Qt::Checked : Qt::Unchecked);
  });
  connect(premultiplied, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (!refreshing_ && state != Qt::PartiallyChecked) {
      apply({.mask = P{.premultiplied = state == Qt::Checked}});
    }
  });
  if (mask_input) {
    hide();
    return;
  }
  auto* actions = new QHBoxLayout; layout_->addLayout(actions);
  auto* select = new QPushButton("Select source", this); select->setObjectName("MaskSelectSource"); actions->addWidget(select);
  connect(select, &QPushButton::clicked, this, [this] {
    commit(); auto ids = sources(); for (auto& id : ids) if (const auto* branch = editor_.session.displayed_document().find_fx_branch_source(id)) id = branch->owner; if (!ids.empty()) finish(editor_.session.set_selection(ids));
  });
  auto* only = new QPushButton("Mask-only source", this); only->setObjectName("MaskOnlySource"); actions->addWidget(only);
  only->setToolTip("Hide source artwork using its existing Visibility property. It remains editable and supplies masks. Restore Visibility in Basic to show it again.");
  connect(only, &QPushButton::clicked, this, [this] {
    commit(); auto ids = sources(); std::erase_if(ids, [&](const auto& id) { return editor_.session.displayed_document().find_fx_branch_source(id); }); if (ids.empty()) return;
    const auto selection = editor_.session.inspected_selection(); const auto inspected = editor_.session.selected_effect();
    auto result = editor_.session.set_selection(ids);
    if (result.ok) result = editor_.hierarchy.set_selection_visibility(core::Visibility::off);
    (void)editor_.session.set_selection(selection.ordered, selection.primary); (void)editor_.session.select_effect(inspected);
    finish(result);
  });
  auto* inspection = new QHBoxLayout; layout_->addLayout(inspection);
  for (const bool preview : {true, false}) {
    auto* button = new HoldCompareButton([this,preview] {
      commit(); const auto result = editor_.effects.begin_effect_compare(selected_(core::EffectType::mask), preview);
      if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
      compare_token_ = editor_.effects.effect_compare_token(); previewed_(); return compare_token_ != 0;
    }, [this] { end_compare(); }, this);
    button->setObjectName(preview ? "MaskPreview" : "MaskBypass");
    button->setText(preview ? "Preview masks" : "Bypass masks");
    button->setAccessibleName(button->text());
    button->setToolTip(preview ? "Hold to inspect this target's combined grayscale coverage" : "Hold to bypass selected masks without editing their enabled state");
    inspection->addWidget(button); compare_buttons_.push_back(button);
  }
  hide();
}

MaskControls::~MaskControls() {
  destroying_ = true;
  for (auto* button : compare_buttons_) button->cancelPreview();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool MaskControls::gestureActive() const { return static_cast<bool>(gesture_); }

void MaskControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  active_ = effect && (mask_input_ ? effect->type != core::EffectType::mask && core::effect_has_mask_input(*effect)
                                   : effect->type == core::EffectType::mask);
  if (compare_token_ && (!active_ || editor_.effects.effect_compare_token() != compare_token_))
    for (auto* button : compare_buttons_) button->cancelPreview();
  setVisible(active_); if (active_) refresh();
}

auto MaskControls::targets() const -> Entries {
  Entries result;
  // A Mask input belongs to entries of any FX Graph node kind.
  for (const auto& target : gesture_ ? gesture_.effects()
                                     : selected_(mask_input_ ? core::EffectType::unknown : core::EffectType::mask)) {
    const auto* effects = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto found = std::ranges::find(*effects, target.effect, &core::EffectEntry::id);
    if (found == effects->end()) continue;
    const bool handled = mask_input_ ? found->type != core::EffectType::mask && core::effect_has_mask_input(*found)
                                     : found->type == core::EffectType::mask;
    if (handled) result.push_back({target,*found});
  }
  return result;
}

std::vector<core::Uuid> MaskControls::sources() const {
  std::vector<core::Uuid> result;
  for (const auto& target : targets()) if (target.entry.mask_source &&
      std::ranges::find(result, *target.entry.mask_source) == result.end()) result.push_back(*target.entry.mask_source);
  return result;
}

void MaskControls::bind(QWidget* field, std::string name, bool animatable) {
  bindings_.leading(editor_, field, {.animatable = animatable, .addresses = [this,name] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect,name)});
    return result;
  }}, [this] { refresh(); changed_(); }, failed_, this);
}

QWidget* MaskControls::row(const char* label, QWidget* field) {
  auto* wrapper = new QWidget(this); auto* layout = new QHBoxLayout(wrapper); layout->setContentsMargins(0,0,0,0);
  auto* caption = new QLabel(label, wrapper); caption->setBuddy(field); layout->addWidget(caption); layout->addWidget(field,1);
  layout_->addWidget(wrapper); return wrapper;
}

bool MaskControls::begin() { return gesture_.begin_effects("Edit Mask", [this] { return targets(); }); }

void MaskControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.submit_effects(p)) return;
  previewed_();
}

void MaskControls::apply(const core::EffectProperties& p) { if (!refreshing_) { commit(); stream(p); commit(); } }

void MaskControls::finish(const core::ActionResult& result) { refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_(); }

void MaskControls::commit() { gesture_.commit(); }

void MaskControls::cancel() { gesture_.cancel(); }

void MaskControls::end_compare() {
  const auto token = std::exchange(compare_token_,0); if (!token) return;
  editor_.effects.end_effect_compare(token); if (!destroying_) previewed_();
}

void MaskControls::refresh_values() {
  if (gesture_) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  if (mask_input_) {
    // Light Rays reads occluders; an FX Graph's Output has no occluder role.
    const bool light_rays = std::ranges::all_of(entries, [](const auto& t) {
      return t.entry.type == core::EffectType::light_rays;
    });
    auto* placement = findChild<QComboBox*>("mask.placement");
    if (auto* model = qobject_cast<QStandardItemModel*>(placement->model())) model->item(3)->setEnabled(light_rays);
    bindings_.refresh();
    return;
  }
  target_row_->setVisible(std::ranges::all_of(entries, [](const auto& t) {
    return core::with_mask_target(t.entry.mask.target, core::MaskTarget::object, false) != core::MaskTarget::none;
  }));
  placement_row_->setVisible(std::ranges::all_of(entries, [](const auto& t) {
    return core::mask_targets(t.entry.mask.target, core::MaskTarget::effect | core::MaskTarget::group);
  }));
  auto* placement = findChild<QComboBox*>("mask.placement");
  const bool group_target = std::ranges::any_of(entries, [](const auto& t) {
    return core::mask_targets(t.entry.mask.target, core::MaskTarget::group);
  });
  if (auto* model = qobject_cast<QStandardItemModel*>(placement->model())) {
    model->item(2)->setEnabled(!group_target); model->item(3)->setEnabled(!group_target);
  }
  bindings_.refresh();
}

void MaskControls::refresh() {
  if (!active_ || gesture_) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}

void MaskControls::number(const char* label, const char* name, double S::* member,
    std::optional<double> P::* edit, double low, double high, double factor) {
  auto* wrapper = ui::make_numeric_field(label,(S{}.*member)*factor,{.object_name=QStringLiteral("mask.")+name,
      .minimum=low*factor,.maximum=high*factor},this);
  auto* field = wrapper->editor(); if (factor == 100) field->setSuffix("%");
  bind(field,std::string("mask.")+name); layout_->addWidget(wrapper);
  updates_.push_back([field,member,factor](const Entries& entries) {
    const auto value = entries.front().entry.mask.*member;
    const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return t.entry.mask.*member != value; });
    set_numeric_mixed(*field,mixed,value*factor);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit,factor](double value) {
    if (!refreshing_) { P p; p.*edit = value/factor; stream({.mask = p}); }
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] { commit(); });
  field->setEditingCanceledCallback([this] { cancel(); });
}

QWidget* MaskControls::reference(bool source) {
  if (source) {
    auto* field = make_fx_source_picker(editor_,this,"mask.source","Mask source",
        &core::EffectProperties::mask_source,[this](const auto& p) { apply(p); });
    field->setToolTip("Live scene-aligned vector, image, gradient/noise appearance, or spatial Field. None bypasses the binding.");
    bind(field,"mask.source",true);
    updates_.push_back([field](const Entries& entries) {
      const auto value = entries.front().entry.mask_source;
      field->setReference(value);
      field->setMixed(std::ranges::any_of(entries,[&](const auto& t) { return t.entry.mask_source != value; }));
    });
    return row("Source",field);
  }
  auto* field = new QComboBox(this); field->setObjectName("mask.target_id");
  field->setAccessibleName("Mask target component"); field->setPlaceholderText(QString(QChar(0x2014)));
  field->setToolTip("All entries in the selected categories, or one stable component identity. Reordering retains a specific binding; deleting its target makes it dormant.");
  bind(field,"mask.target_id",false);
  updates_.push_back([this,field](const Entries& entries) {
    std::vector<std::pair<QString,QString>> choices{{"All selected components",{}}};
    const auto& doc = editor_.session.displayed_document();
    const auto add = [&](const core::Uuid& id, const std::string& label) { choices.push_back({QString::fromStdString(label),QString::fromStdString(id.text())}); };
    {
      const auto& first = entries.front();
      if (core::mask_targets(first.entry.mask.target, core::MaskTarget::effect | core::MaskTarget::group)) {
        if (const auto* effects = doc.effects.effect_entries(first.selection.definition)) for (const auto& fx : *effects)
          if (fx.type != core::EffectType::mask && !core::effect_inside_mask(*effects,fx.group) &&
              core::mask_targets(first.entry.mask.target, fx.type == core::EffectType::group ? core::MaskTarget::group : core::MaskTarget::effect))
            add(fx.id,fx.type == core::EffectType::group ? fx.group_name : "FX " + std::to_string(&fx-effects->data()+1) + " · " + std::string(core::effect_type_display_name(fx.type)));
      }
      if (core::mask_targets(first.entry.mask.target, core::MaskTarget::fill | core::MaskTarget::stroke)) {
        const auto add_appearance = [&](const auto& entry, const std::string& label) {
          if (core::mask_targets(first.entry.mask.target, entry.kind == core::AppearanceEntryKind::fill ? core::MaskTarget::fill : core::MaskTarget::stroke))
            add(entry.id, label + (entry.kind == core::AppearanceEntryKind::fill ? " · Fill" : " · Stroke"));
        };
        for (const auto& owner : doc.appearance.style_owners(first.selection.definition)) {
          if (const auto* appearance = doc.appearance.appearance_of(owner)) {
            for (const auto& entry : appearance->base_entries) add_appearance(entry,doc.object_of(owner)->name);
            for (const auto& tag_id : appearance->style_tags) if (const auto* tag = doc.appearance.find_style_tag(tag_id))
              if (const auto* style = doc.appearance.find_style_definition(tag->definition)) for (const auto& entry : style->entries)
                add_appearance(entry,style->name);
          }
        }
      }
    }
    const QSignalBlocker blocker(field); bool same = field->count() == int(choices.size());
    field->setEnabled(std::ranges::all_of(entries, [&](const auto& t) { return t.selection.definition == entries.front().selection.definition; }));
    for (int i = 0; same && i < field->count(); ++i) same = field->itemText(i) == choices[i].first && field->itemData(i).toString() == choices[i].second;
    if (!same) { field->clear(); for (const auto& [label,id] : choices) field->addItem(label,id); }
    const auto value = [](const Target& t) { return t.entry.mask_target; };
    const auto first = value(entries.front()); const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return value(t) != first; });
    field->setProperty("vectoMixed",mixed); field->setCurrentIndex(mixed ? -1 : field->findData(first ? QString::fromStdString(first->text()) : QString{}));
  });
  const auto submit = [this](std::optional<core::Uuid> id) {
    core::EffectProperties p; p.mask_target = id; apply(p);
  };
  connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,field,submit](int index) {
    if (refreshing_ || index < 0) return;
    const auto id = field->itemData(index).toString().toStdString(); submit(id.empty() ? std::nullopt : std::optional{core::Uuid{id}});
  });
  bind_property_default(field,std::optional<core::Uuid>{},submit); return row("Component",field);
}

void MaskControls::target_categories() {
  using T = core::MaskTarget;
  auto* field = new MenuButton(this); field->setObjectName("mask.target");
  field->setAccessibleName("Mask target categories"); field->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  field->setToolTip("Toggle whole categories independently. Object output masks the final composite; no categories bypasses the mask.");
  auto* menu = new QMenu(field); auto* panel = new QWidget(menu);
  auto* layout = new QVBoxLayout(panel); layout->setContentsMargins(10,10,10,10); layout->setSpacing(6);
  const auto reset = [this](T value) { apply({.mask=P{.target=value},.mask_target=std::optional<core::Uuid>{}}); };
  bind(field,"mask.target"); bind_property_default(field,S{}.target,reset);
  std::vector<std::pair<T,MixedStateCheckBox*>> choices;
  for (const auto& [category,label] : std::array<std::pair<T,const char*>,5>{{
      {T::object,"Object output"},{T::fill,"Fill"},{T::stroke,"Stroke"},{T::effect,"FX"},{T::group,"FX Groups"}}}) {
    auto* check = new MixedStateCheckBox(label,panel,core::mask_targets(S{}.target,category));
    check->setObjectName("mask.target." + QString::fromUtf8(core::mask_enum_name(category).data()));
    check->setAccessibleName(QString("Mask %1").arg(label)); layout->addWidget(check);
    bind(check,"mask.target"); bind_property_default(check,S{}.target,reset); choices.emplace_back(category,check);
    connect(check,&QCheckBox::checkStateChanged,this,[this,category](Qt::CheckState state) {
      if (!refreshing_ && state != Qt::PartiallyChecked) toggle_target(category,state == Qt::Checked);
    });
  }
  auto* action = new QWidgetAction(menu); action->setDefaultWidget(panel); menu->addAction(action); field->setMenu(menu);
  connect(menu,&QMenu::aboutToShow,this,[this,panel] { commit(); refresh(); panel->adjustSize(); });
  updates_.push_back([field,choices](const Entries& entries) {
    QStringList labels; bool any_mixed = false;
    for (const auto& [category,check] : choices) {
      const bool value = core::mask_targets(entries.front().entry.mask.target,category);
      const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return core::mask_targets(t.entry.mask.target,category) != value; });
      const QSignalBlocker blocker(check); check->setCheckState(mixed ? Qt::PartiallyChecked : value ? Qt::Checked : Qt::Unchecked);
      any_mixed |= mixed; if (value || mixed) labels.push_back(check->text());
    }
    field->setProperty("vectoMixed",any_mixed);
    field->setText(any_mixed ? QString(QChar(0x2014)) : labels.empty() ? "None" : labels.size() > 2 ? QString("%1 components").arg(labels.size()) : labels.join(", "));
  });
  row("Target",field);
}

void MaskControls::toggle_target(core::MaskTarget category, bool enabled) {
  commit(); const auto entries = targets(); if (!begin()) return;
  for (const auto& target : entries) {
    P patch{.target=core::with_mask_target(target.entry.mask.target,category,enabled)};
    if (core::mask_targets(*patch.target,core::MaskTarget::group) &&
        (target.entry.mask.placement == core::MaskPlacement::contribution || target.entry.mask.placement == core::MaskPlacement::occluder))
      patch.placement = core::MaskPlacement::output;
    if (!gesture_.check(editor_.effects.set_effect_properties({target.selection},{.mask=patch,.mask_target=std::optional<core::Uuid>{}}))) return;
  }
  commit();
}

}  // namespace vecto::ui::windows
