#include "effector_assignment_controls.hpp"
#include "attribute_help.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/field_parameter_targets.hpp"
#include "vecto/core/physics_commands.hpp"

namespace vecto::ui::windows {

AssignmentControls::AssignmentControls(vecto::core::EditorServices& editor, Mode mode, std::function<void()> committed,
                   std::function<void(QString)> failed, QWidget* parent,
                   std::function<void()> preview, std::function<core::SelectionState()> selection)
  : QScrollArea(parent), editor_(editor), mode_(mode), committed_(std::move(committed)),
      failed_(std::move(failed)), preview_(preview ? std::move(preview) : committed_), selection_(std::move(selection)) {
  setFrameShape(QFrame::NoFrame); setWidgetResizable(true); refresh();
}

void AssignmentControls::refresh() {
  if (numeric_edit_ && editor_.session.transaction_active()) return;
  numeric_edit_.release();
  const auto primary = assignment_selection().primary;
  const bool same_context = displayed_primary_ == primary;
  const bool supported = primary && (mode_ == Mode::effectors
      ? effector_assignments(*primary) != nullptr : assignments(*primary) != nullptr);
  // The desktop refreshes even hidden assignment panels while scrubbing.
  // Retain an unsupported owner's empty page instead of queuing a new retired
  // widget tree on every frame before DeferredDelete can be processed.
  if (same_context && !supported && !displayed_supported_ && widget()) return;
  // Sampling and unrelated authored edits leave this page intact. Compare
  // just its assignments/catalog metadata when the document revision changes.
  std::optional<PageState> next_state;
  if (same_context && supported && displayed_supported_ && widget() &&
      displayed_selection_ == assignment_selection().ordered &&
      displayed_session_ == editor_.session.document_session_generation()) {
    // An FX's targets can follow a sampled mode (Posterize Channels, Colorize),
    // so compare them too; the rest of the page only changes with authored edits.
    const auto targets_changed = [&] {
      if (mode_ != Mode::fields || !displayed_page_state_ || !core::field_effect(editor_.session.document(), *primary)) return false;
      std::vector<std::pair<std::string, QString>> targets;
      for (const auto& target : modifier_targets(*primary)) targets.emplace_back(target.property, target.label);
      return targets != displayed_page_state_->targets;
    };
    if (displayed_revision_ != editor_.session.document().mutation_revision() || targets_changed()) next_state = page_state(*primary);
    if (!next_state || next_state == displayed_page_state_) {
      displayed_revision_ = editor_.session.document().mutation_revision();
      for (const auto& refresh_value : value_refreshers_) refresh_value();
      return;
    }
  }
  if (!supported) displayed_page_state_.reset();
  else displayed_page_state_ = next_state ? std::move(*next_state) : page_state(*primary);
  setToolTip(QString{});
  displayed_supported_ = supported;
  displayed_selection_ = assignment_selection().ordered;
  displayed_session_ = editor_.session.document_session_generation();
  displayed_revision_ = editor_.session.document().mutation_revision();
  value_refreshers_.clear();
  pending_vertical_scroll_ = same_context ? verticalScrollBar()->value() : 0;
  pending_horizontal_scroll_ = same_context ? horizontalScrollBar()->value() : 0;
  displayed_primary_ = primary;
  auto* page = new QWidget; auto* layout = new QVBoxLayout(page); layout->setContentsMargins(8,8,8,8);
  layout->setAlignment(Qt::AlignTop);
  layout->setSizeConstraint(QLayout::SetMinimumSize);
  if (!primary) { setToolTip(QStringLiteral("Select an assignment owner")); replace(page); return; }
  if (mode_ == Mode::effectors) build_effectors(*layout, *primary); else build_fields(*layout, *primary);
  layout->addStretch(); replace(page);
}

core::SelectionState AssignmentControls::assignment_selection() const { return selection_ ? selection_() : editor_.session.inspected_selection(); }

auto AssignmentControls::page_state(const core::Uuid& owner) const -> PageState {
  PageState state;
  const auto& document = editor_.session.document();
  state.owner_kind = document.node_kind(owner);
  if (mode_ == Mode::effectors) {
    if (const auto* values = effector_assignments(owner)) state.effectors = *values;
    for (const auto& item : document.effectors())
      state.references.push_back({item.id, item.name, static_cast<int>(item.kind)});
    if (const auto* cloner = document.find_generate_modifier(owner)) {
      state.cloner = core::clones_child_sources(cloner->kind);
      for (const auto& item : cloner->cloner_components)
        state.components.push_back({item.id, item.name, static_cast<int>(item.kind)});
    }
  } else {
    if (const auto* values = assignments(owner)) state.fields = *values;
    for (const auto& item : document.fields())
      state.references.push_back({item.id, item.name, static_cast<int>(item.kind)});
    for (const auto& target : modifier_targets(owner)) state.targets.emplace_back(target.property, target.label);
  }
  return state;
}

void AssignmentControls::replace(QWidget* page) {
  if (auto* old = takeWidget()) { old->hide(); old->deleteLater(); }
  setWidget(page);
  verticalScrollBar()->setValue(std::min(
      pending_vertical_scroll_, verticalScrollBar()->maximum()));
  horizontalScrollBar()->setValue(std::min(
      pending_horizontal_scroll_, horizontalScrollBar()->maximum()));
}

void AssignmentControls::finish(const vecto::core::ActionResult& result) {
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
  // Hosted FX panels can legitimately skip their outer inspector refresh.
  // Retire a changed page after the sending control finishes its signal.
  QTimer::singleShot(0, this, [this] { refresh(); });
  committed_();
}

const std::vector<vecto::core::EffectorAssignment>* AssignmentControls::effector_assignments(
    const vecto::core::Uuid& owner) const {
  if (const auto* points = editor_.session.document().point_source(owner)) return &points->effectors;
  if (const auto* text = editor_.session.document().find_text(owner))
    return &text->effectors;
  if (const auto* blend = editor_.session.document().find_blend(owner))
    return &blend->effectors;
  const auto* generator = editor_.session.document().find_generate_modifier(owner);
  return generator &&
          (vecto::core::clones_child_sources(generator->kind) ||
           generator->kind == vecto::core::GenerateModifierKind::halftone ||
           generator->kind == vecto::core::GenerateModifierKind::speed_lines ||
           generator->kind == vecto::core::GenerateModifierKind::image_trace ||
           generator->kind == vecto::core::GenerateModifierKind::circle_packing ||
           generator->kind == vecto::core::GenerateModifierKind::puzzle ||
           generator->kind == vecto::core::GenerateModifierKind::repeat ||
           generator->kind ==
               vecto::core::GenerateModifierKind::connect_nearest)
      ? &generator->cloner_effectors : nullptr;
}

void AssignmentControls::build_effectors(QVBoxLayout& layout, const vecto::core::Uuid& owner) {
  const auto* values = effector_assignments(owner);
  const auto* cloner = editor_.session.document().find_generate_modifier(owner);
  if (!values) {
    setToolTip(QStringLiteral("Select a Text, Blend, Cloner, Halftone, or Connect Nearest generator"));
    return;
  }
  auto* create_row = new QWidget; auto* create_layout = new QHBoxLayout(create_row);
  create_layout->setContentsMargins(0, 0, 0, 0); create_layout->setSpacing(6);
  auto* create = new QComboBox; create->setObjectName(QStringLiteral("CreateEffectorType"));
  for (const auto& entry : kEffectorCreationCatalog)
    create->addItem(QString::fromLatin1(entry.name) + QStringLiteral(" Effector"),
                    static_cast<int>(entry.kind));
  auto* button = new QPushButton(QStringLiteral("Create && Assign"));
  button->setAccessibleName(QStringLiteral("Create & Assign"));
  button->setObjectName(QStringLiteral("CreateAndAssignEffector"));
  connect(button, &QPushButton::clicked, button, [this, create] {
    finish(editor_.fields.create_effector(static_cast<vecto::core::EffectorKind>(create->currentData().toInt()),
                                   vecto::core::CreationMode::child));
  });
  create_layout->addWidget(create, 1); create_layout->addWidget(button);
  layout.addWidget(new QLabel(QStringLiteral("Create new Effector"))); layout.addWidget(create_row);
  auto* existing = new QComboBox; existing->addItem(QStringLiteral("Assign existing…"), QString{});
  for (const auto& candidate : editor_.session.document().effectors())
    if (std::ranges::none_of(*values, [&](const auto& assignment) {
          return assignment.effector_id == candidate.id; }))
      existing->addItem(QString::fromStdString(candidate.name), QString::fromStdString(candidate.id.text()));
  auto* assign = new QPushButton(QStringLiteral("Assign Existing"));
  connect(assign, &QPushButton::clicked, assign, [this, owner, existing] {
    if (existing->currentData().toString().isEmpty()) return;
    auto values = *effector_assignments(owner);
    values.push_back({vecto::core::Uuid{existing->currentData().toString().toStdString()}, 1.0, {}, {}});
    finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
  });
  layout.addWidget(existing); layout.addWidget(assign);
  for (std::size_t index = 0; index < values->size(); ++index) {
    const auto assignment = (*values)[index];
    const auto* effector = editor_.session.document().find_effector(assignment.effector_id);
    auto* row = new QWidget; auto* horizontal = new QHBoxLayout(row); horizontal->setContentsMargins(0,0,0,0);
    horizontal->addWidget(new QLabel(effector ? QString::fromStdString(effector->name) : QStringLiteral("Missing Effector")));
    horizontal->addWidget(new QLabel(QStringLiteral("Member Pivot")));
    auto* pivot = new QComboBox;
    pivot->setObjectName(QStringLiteral("EffectorAssignmentMemberPivot"));
    pivot->setAccessibleName(QStringLiteral("Generated member pivot for this assignment"));
    static constexpr std::pair<const char*, const char*> pivots[]{
        {"pivot","Pivot"},{"top-left","Top Left"},{"top-center","Top Center"},
        {"top-right","Top Right"},{"left","Left"},{"center","Center"},
        {"right","Right"},{"bottom-left","Bottom Left"},
        {"bottom-center","Bottom Center"},{"bottom-right","Bottom Right"},
        {"baseline","Baseline (Text)"}};
    for (const auto& [key, label] : pivots)
      pivot->addItem(QString::fromLatin1(label), QString::fromLatin1(key));
    pivot->setCurrentIndex(static_cast<int>(assignment.member_anchor));
    bind_effector_default(pivot, owner, assignment.effector_id, &core::EffectorAssignment::member_anchor);
    horizontal->addWidget(pivot);
    auto* strength_scrub = new vecto::ui::NumericField(QStringLiteral("Strength"), 100.0, row);
    auto* strength = strength_scrub->editor(); strength->setRange(-100, 100);
    strength->setDecimals(1); strength->setSingleStep(0.1); strength->setScrubStep(0.1);
    strength->setSuffix(QStringLiteral("%")); strength->setValue(assignment.strength * 100.0);
    const auto property = core::sampler_strength_property(assignment.effector_id);
    AnimationKeyButton* key{};
    if (core::sampler_strength_assignment(editor_.session.displayed_document(), owner, property)) {
      key = bind_authored_key(editor_, {.animatable=true,
          .addresses=[this, target=assignment.effector_id] { return effector_strength_addresses(target); }},
          committed_, failed_, strength, strength_scrub);
      strength_scrub->setLeadingWidget(key);
    }
    const auto refresh_strength = [this, target=assignment.effector_id, strength, key] {
      const QSignalBlocker blocker(strength);
      show_component_numeric_mixed(*strength, editor_.session.displayed_document(), effector_strength_addresses(target), 100.0);
      if (key) key->refresh();
    };
    refresh_strength();
    value_refreshers_.push_back(refresh_strength);
    horizontal->addWidget(strength_scrub);
    QComboBox* grouping{};
    QComboBox* selection{};
    QComboBox* weights{};
    if (editor_.session.document().find_text(owner)) {
      horizontal->addWidget(new QLabel(QStringLiteral("Affect")));
      grouping = new QComboBox;
      grouping->setObjectName(QStringLiteral("TextEffectorGrouping"));
      grouping->setAccessibleName(QStringLiteral("Text members affected by this Effector"));
      grouping->addItem(QStringLiteral("Characters"), QStringLiteral("character"));
      grouping->addItem(QStringLiteral("Words"), QStringLiteral("word"));
      grouping->addItem(QStringLiteral("Lines"), QStringLiteral("line"));
      grouping->setCurrentIndex(static_cast<int>(assignment.text_grouping));
      bind_effector_default(grouping, owner, assignment.effector_id, &core::EffectorAssignment::text_grouping);
      horizontal->addWidget(grouping);
    } else if (cloner && vecto::core::clones_child_sources(cloner->kind)) {
      const auto resource_combo = [&](vecto::core::ComponentResourceKind kind,
                                      const std::optional<vecto::core::Uuid>& selected) {
        auto* combo = new QComboBox; combo->addItem(kind == vecto::core::ComponentResourceKind::selection_set
            ? QStringLiteral("All selection") : QStringLiteral("No weight map"), QString{});
        for (const auto& resource : cloner->cloner_components) if (resource.kind == kind)
          combo->addItem(QString::fromStdString(resource.name), QString::fromStdString(resource.id.text()));
        if (selected) { const int current = combo->findData(QString::fromStdString(selected->text()));
          if (current >= 0) combo->setCurrentIndex(current); }
        return combo;
      };
      selection = resource_combo(vecto::core::ComponentResourceKind::selection_set,
                                 assignment.selection_id);
      weights = resource_combo(vecto::core::ComponentResourceKind::weight_map,
                               assignment.weight_map_id);
      selection->setObjectName(QStringLiteral("EffectorAssignmentSelection"));
      selection->setAccessibleName(QStringLiteral("Assignment selection set"));
      weights->setObjectName(QStringLiteral("EffectorAssignmentWeights"));
      weights->setAccessibleName(QStringLiteral("Assignment weight map"));
      bind_effector_default(selection, owner, assignment.effector_id, &core::EffectorAssignment::selection_id);
      bind_effector_default(weights, owner, assignment.effector_id, &core::EffectorAssignment::weight_map_id);
      horizontal->addWidget(selection); horizontal->addWidget(weights);
    }
    auto* up = new QPushButton; auto* down = new QPushButton;
    set_icon_button(up, u"chevron-up", QStringLiteral("Move assignment up"), {16, 16});
    set_icon_button(down, u"chevron-down", QStringLiteral("Move assignment down"), {16, 16});
    auto* remove = new QPushButton(QStringLiteral("Remove"));
    up->setEnabled(index > 0); down->setEnabled(index + 1 < values->size());
    horizontal->addWidget(up); horizontal->addWidget(down); horizontal->addWidget(remove);
    connect(up, &QPushButton::clicked, up, [this, owner, index] {
      auto values = *effector_assignments(owner);
      std::swap(values[index], values[index - 1]); finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
    });
    connect(down, &QPushButton::clicked, down, [this, owner, index] {
      auto values = *effector_assignments(owner);
      std::swap(values[index], values[index + 1]); finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
    });
    bind_strength(strength, owner, assignment.effector_id, true);
    connect(pivot, &QComboBox::activated, pivot,
            [this, owner, index, pivot] {
      auto values = *effector_assignments(owner);
      const auto parsed = vecto::core::parse_generated_member_anchor(
          pivot->currentData().toString().toStdString());
      if (!parsed) return;
      values[index].member_anchor = *parsed;
      finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
    });
    if (grouping)
      connect(grouping, &QComboBox::activated, grouping,
              [this, owner, index, grouping] {
        auto values = *effector_assignments(owner);
        const auto parsed = vecto::core::parse_text_effector_grouping(
            grouping->currentData().toString().toStdString());
        if (!parsed) return;
        values[index].text_grouping = *parsed;
        finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
      });
    if (selection)
      connect(selection, &QComboBox::activated, selection, [this, owner, index, selection] {
        auto values = *effector_assignments(owner);
        const auto id = selection->currentData().toString();
        values[index].selection_id = id.isEmpty() ? std::nullopt
            : std::optional<vecto::core::Uuid>{vecto::core::Uuid{id.toStdString()}};
        finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
      });
    if (weights)
      connect(weights, &QComboBox::activated, weights, [this, owner, index, weights] {
        auto values = *effector_assignments(owner);
        const auto id = weights->currentData().toString();
        values[index].weight_map_id = id.isEmpty() ? std::nullopt
            : std::optional<vecto::core::Uuid>{vecto::core::Uuid{id.toStdString()}};
        finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
      });
    connect(remove, &QPushButton::clicked, remove, [this, owner, index] {
      auto values = *effector_assignments(owner);
      values.erase(values.begin() + static_cast<std::ptrdiff_t>(index)); finish(editor_.fields.set_effector_assignments(owner, std::move(values)));
    });
    layout.addWidget(row);
  }
}

std::vector<ModifierTargetOption> AssignmentControls::modifier_targets(
    const vecto::core::Uuid& owner) const {
  return field_target_options(editor_.session.displayed_document(), owner);
}

const std::vector<vecto::core::FieldAssignment>* AssignmentControls::assignments(const vecto::core::Uuid& owner) const {
  const auto& document = editor_.session.document();
  // Owners whose list reads nothing show no Fields list: a Field kind without layer inputs
  // (as displayed, since the kind can be sampled) and Generate kinds without Field targets.
  if (document.find_field(owner)) {
    const auto* shown = editor_.session.displayed_document().find_field(owner);
    if (!shown || !(shown->kind == core::FieldKind::time || core::field_accepts_parameter_inputs(shown->kind)))
      return nullptr;
  } else if (const auto* generate = document.find_generate_modifier(owner);
             generate && (generate->kind == core::GenerateModifierKind::connect_nearest ||
                          generate->kind == core::GenerateModifierKind::point_loom)) {
    return nullptr;
  }
  return core::field_layers(document, owner);
}

std::vector<core::AnimationPropertyAddress> AssignmentControls::effector_strength_addresses(const core::Uuid& effector) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto property = core::sampler_strength_property(effector);
  for (const auto& owner : assignment_selection().ordered)
    if (core::sampler_strength_assignment(editor_.session.document(), owner, property))
      result.push_back({owner, property});
  return result;
}

void AssignmentControls::finish_strength(bool commit) {
  if (!numeric_edit_) {
    if (!commit) QTimer::singleShot(0, this, [this] { refresh(); });
    return;
  }
  if (commit) numeric_edit_.commit(); else numeric_edit_.cancel();
}

void AssignmentControls::finish_numeric_edit(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  QTimer::singleShot(0, this, [this] {
    const QPointer<AssignmentControls> alive(this);
    const QPointer<QWidget> previous = widget();
    committed_();
    if (alive && widget() == previous) refresh();
  });
}

void AssignmentControls::bind_strength(ui::ScrubbableDoubleSpinBox* field, core::Uuid owner,
                   core::Uuid target, bool effector) {
  field->setObjectName((effector ? QStringLiteral("EffectorAssignmentStrength_")
                                : QStringLiteral("FieldAssignmentStrength_")) +
                       QString::fromStdString(target.text()));
  field->setAccessibleName(QStringLiteral("Assignment strength"));
  field->setKeyboardTracking(false);
  field->setScrubModifierSteps(0.01, 1.0);
  connect(field, &QDoubleSpinBox::valueChanged, field,
          [this, owner, target, effector](double percent) {
    if (!numeric_edit_.begin("Assignment Strength")) {
      QTimer::singleShot(0, this, [this] { refresh(); });
      return;
    }
    const auto edit = [percent](auto& assignment) { assignment.strength = percent / 100.0; };
    core::ActionResult result{true, {}};
    if (effector) {
      for (const auto& address : effector_strength_addresses(target)) {
        result = edit_effector_assignment(address.owner, target, edit);
        if (!result.ok) break;
      }
    } else {
      result = editor_.session.document().physics.find_physics_constraint(owner)
          ? editor_.physics.edit_constraint_property(core::constraint_field_property(target),percent/100.0)
          : edit_field_assignment(owner, target, edit);
    }
    if (numeric_edit_.check(result)) preview_();
  });
  connect(field, &QDoubleSpinBox::editingFinished, field, [this] { finish_strength(true); });
  field->setEditingCanceledCallback([this] { finish_strength(false); });
}

void AssignmentControls::build_echo_properties(QVBoxLayout& form, std::size_t index) {
  auto* response = new QComboBox;
  response->setObjectName(QStringLiteral("FieldLayer_echo_response"));
  response->setAccessibleName(QStringLiteral("Echo response"));
  response->addItems({QStringLiteral("Trail"), QStringLiteral("Spring"), QStringLiteral("Trail + Spring")});
  response->setToolTip(QStringLiteral("Process the layers above Echo using their actual timeline history. Spring permits overshoot; add a Clamp layer to limit it."));
  bind_combo_default(response, 0); bind_layer_key(response, index, "echo_response");
  const auto refresh = [this, response, index] {
    const auto value = layer_display_value(index, "echo_response");
    set_combo_mixed(*response, !value, value ? int(std::get<std::int64_t>(*value)) : -1, {},
                    QStringLiteral("Mixed"));
  };
  refresh(); value_refreshers_.push_back(refresh);
  connect(response, &QComboBox::activated, response, [this, index](int value) {
    if (value >= 0) finish(edit_layer(index, [=](auto& layer) { layer.echo_response = core::FieldEchoResponse(value); }));
  });
  labeled_layer_row(form, QStringLiteral("Response"), response);
  layer_number(form, index, "echo_frames", "History Frames", &core::FieldAssignment::echo_frames, 1, core::kMaxFieldEchoFrames);
  layer_number(form, index, "echo_fade", "Fade", &core::FieldAssignment::echo_fade, 0, 1, 100);
  layer_number(form, index, "echo_spring", "Spring Time", &core::FieldAssignment::echo_spring, 1, 120);
  layer_number(form, index, "echo_damping", "Damping", &core::FieldAssignment::echo_damping, 0, 1, 100);
}

std::vector<core::Uuid> AssignmentControls::field_owners() const {
  std::vector<core::Uuid> result;
  for (const auto& owner : assignment_selection().ordered) if (assignments(owner)) result.push_back(owner);
  return result;
}

bool AssignmentControls::matching_layer(const std::vector<core::FieldAssignment>& layers, std::size_t index) const {
  if (!assignment_selection().primary) return false;
  const auto* primary = assignments(*assignment_selection().primary);
  if (!primary || index >= layers.size() || index >= primary->size() || layers[index].kind != (*primary)[index].kind) return false;
  const auto parent_index = [](const auto& list, const auto& layer) {
    return layer.parent_id ? std::ranges::find(list, *layer.parent_id, &core::FieldAssignment::id) - list.begin() : -1;
  };
  return parent_index(layers, layers[index]) == parent_index(*primary, (*primary)[index]);
}

std::vector<core::AnimationPropertyAddress> AssignmentControls::layer_addresses(std::size_t index, std::string_view member) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& owner : field_owners()) {
    const auto* layers = assignments(owner);
    if (layers && matching_layer(*layers, index)) result.push_back(core::field_layer_address(editor_.session.document(), owner, core::field_layer_property((*layers)[index].id, member)));
  }
  return result;
}

AnimationKeyButton* AssignmentControls::bind_layer_key(QWidget* widget, std::size_t index, std::string member) {
  bind_attribute_help(widget, QString::fromStdString("layer." + member));
  if(auto* row=dynamic_cast<ui::NumericField*>(widget->parentWidget()))
    bind_attribute_help(row, QString::fromStdString("layer." + member));
  auto* key = component_key(editor_, widget->accessibleName(), [this, index, member] {
    return layer_addresses(index, member);
  }, committed_, failed_, widget, widget);
  key->hide(); value_refreshers_.push_back([key] { key->refresh(); }); return key;
}

std::optional<core::AnimationValue> AssignmentControls::layer_display_value(std::size_t index, std::string_view member) const {
  std::optional<core::AnimationValue> result;
  for (const auto& address : layer_addresses(index, member)) {
    const auto value = core::animation_base_value(editor_.session.displayed_document(), address.owner, address.property);
    if (result && result != value) return {};
    result = value;
  }
  return result;
}

void AssignmentControls::rebuild_fields() {
  displayed_page_state_.reset(); displayed_revision_ = 0; refresh();
}

void AssignmentControls::set_layer_mode(core::FieldAssignment& layer, core::FieldLayerMode mode) {
  if (layer.mode == core::FieldLayerMode::mask && mode == core::FieldLayerMode::value &&
      layer.kind == core::FieldLayerKind::source && layer.value_type == core::FieldValueType::scalar &&
      std::ranges::any_of(layer.target_properties, [](const auto& target) { return bool(core::field_vector_target(target)); }) &&
      std::ranges::all_of(layer.target_properties, [](const auto& target) {
        return core::field_vector_target(target) || core::field_vector_component(target);
      })) layer.value_type = core::FieldValueType::vector2;
  layer.mode = mode;
  if (mode == core::FieldLayerMode::value && layer.kind == core::FieldLayerKind::source &&
      (layer.blend_mode == core::FieldBlendMode::multiply || layer.blend_mode == core::FieldBlendMode::divide) &&
      layer.low == 0 && layer.high == 1) { layer.low = 1; layer.high = 2; }
}

void AssignmentControls::default_optical_flow_vector_range(core::FieldAssignment& layer) const {
  // Optical Flow and Growth Vector2 values are movement in document units, limited to the
  // layer range; an untouched 0-1 range becomes a wide symmetric limit.
  constexpr double limit = 1000.0;
  const auto* field = editor_.session.displayed_document().find_field(layer.field_id);
  if (!field || (field->kind != core::FieldKind::optical_flow && field->kind != core::FieldKind::growth) ||
      layer.mode != core::FieldLayerMode::value ||
      layer.value_type != core::FieldValueType::vector2 || layer.vector_low != core::Point{} ||
      layer.vector_high != core::Point{1.0, 1.0}) return;
  layer.vector_low = {-limit, -limit}; layer.vector_high = {limit, limit};
}

std::vector<ModifierTargetOption> AssignmentControls::shared_field_targets(const core::Uuid& owner) const {
  auto options = modifier_targets(owner);
  for (const auto& other : field_owners()) {
    const auto available = modifier_targets(other);
    std::erase_if(options, [&](const auto& option) {
      return std::ranges::none_of(available, [&](const auto& target) { return core::material_field_targets(editor_.session.displayed_document(), owner, {target.property}).front() == option.property; });
    });
  }
  return options;
}

MenuButton* AssignmentControls::layer_targets_button(const core::Uuid& owner, std::vector<std::string> selected,
    std::function<void(std::vector<std::string>)> changed, bool creation) {
  auto* button = new MenuButton; auto* menu = new QMenu(button); button->setMenu(menu);
  button->setObjectName(creation ? "CreateFieldTargets" : "ModifierFieldTargets");
  button->setAccessibleName(QStringLiteral("Target attributes"));
  bind_attribute_help(button, "layer.targets");
  const auto options = shared_field_targets(owner);
  auto* all = menu->addAction(QStringLiteral("All"));
  auto* none = menu->addAction(QStringLiteral("None"));
  menu->addSeparator();
  std::vector<QAction*> actions;
  for (const auto& option : options) {
    auto* parent = menu;
    if (options.size() > 12) for (const auto& group : option.groups) {
      QMenu* submenu = nullptr;
      for (auto* item : parent->actions()) if (item->menu() && item->text() == group) { submenu = item->menu(); break; }
      parent = submenu ? submenu : parent->addMenu(group);
    }
    parent->setToolTipsVisible(true);
    auto* action = parent->addAction(option.label); action->setCheckable(true);
    action->setData(QString::fromStdString(option.property));
    action->setChecked((option.included_in_all && std::ranges::find(selected, "*") != selected.end()) || std::ranges::find(selected, option.property) != selected.end());
    actions.push_back(action);
  }
  std::vector<std::array<std::size_t, 3>> vectors;
  for (std::size_t i = 0; i < options.size(); ++i) if (auto vector = core::field_vector_target(options[i].property)) {
    const auto x = std::ranges::find(options, vector->x, &ModifierTargetOption::property);
    const auto y = std::ranges::find(options, vector->y, &ModifierTargetOption::property);
    if (x != options.end() && y != options.end()) vectors.push_back({i, std::size_t(x - options.begin()), std::size_t(y - options.begin())});
  }
  const auto update = [button, actions, vectors] {
    std::vector<bool> covered(actions.size());
    for (const auto& [xy, x, y] : vectors) {
      const bool compound = actions[xy]->isChecked();
      if (compound) { actions[x]->setChecked(false); actions[y]->setChecked(false); }
      actions[xy]->setEnabled(!actions[x]->isChecked() && !actions[y]->isChecked());
      actions[x]->setEnabled(!compound); actions[y]->setEnabled(!compound);
      actions[xy]->setToolTip(actions[xy]->isEnabled() ? QString{} : QStringLiteral("Clear the individual axes to select the combined value."));
      for (auto axis : {x, y}) actions[axis]->setToolTip(compound ? QStringLiteral("Clear the combined value to select individual axes.") : QString{});
    }
    for (std::size_t i = 0; i < actions.size(); ++i) covered[i] = actions[i]->isChecked();
    for (const auto& [xy, x, y] : vectors) {
      if (covered[xy]) covered[x] = covered[y] = true;
      else if (covered[x] && covered[y]) covered[xy] = true;
    }
    QStringList names; for (const auto* action : actions) if (action->isChecked()) names.push_back(action->text());
    button->setText(!covered.empty() && std::ranges::all_of(covered, [](bool on) { return on; }) ? QStringLiteral("Attributes: All")
        : names.empty() ? QStringLiteral("Attributes: None") : names.size() == 1 ? names.front() : QStringLiteral("Attributes: %1").arg(names.size()));
    button->setToolTip(names.join(QStringLiteral(", ")));
  };
  update(); button->setEnabled(!options.empty());
  const auto publish = [actions, options, changed, update] {
    update();
    std::vector<std::string> values;
    for (std::size_t i = 0; i < actions.size(); ++i) if (actions[i]->isChecked()) values.push_back(options[i].property);
    // Explicit membership preserves the heterogeneous selection's shared intersection.
    changed(std::move(values));
  };
  const auto select_all = [actions, options, publish](bool on) {
    for (std::size_t i = 0; i < actions.size(); ++i) actions[i]->setChecked(on && options[i].included_in_all);
    publish();
  };
  connect(all, &QAction::triggered, button, [select_all] { select_all(true); });
  connect(none, &QAction::triggered, button, [select_all] { select_all(false); });
  for (auto* action : actions) connect(action, &QAction::triggered, button, publish);
  bind_property_default(button, std::vector<std::string>{"*"}, [select_all](auto) { select_all(true); });
  return button;
}

void AssignmentControls::add_field_layer(core::FieldLayerKind kind, core::Uuid source) {
  std::vector<std::pair<core::Uuid, std::vector<core::FieldAssignment>>> lists;
  std::optional<std::size_t> selected;
  if (assignment_selection().primary && selected_layer_) {
    const auto* primary = assignments(*assignment_selection().primary);
    const auto it = std::ranges::find(*primary, *selected_layer_, &core::FieldAssignment::id);
    if (it != primary->end()) selected = std::size_t(it - primary->begin());
  }
  for (const auto& owner : field_owners()) {
    auto next = *core::field_layers(editor_.session.displayed_document(), owner);
    core::FieldAssignment layer; layer.kind = kind; layer.field_id = source; layer.target_properties = creation_targets_;
    if (kind == core::FieldLayerKind::remap) {
      layer.remap = linear_profile_default(0, 1); for (auto& point : layer.remap) point.id = core::make_uuid_v7();
    }
    if (selected && matching_layer(next, *selected)) {
      const auto& anchor = next[*selected];
      layer.parent_id = anchor.kind == core::FieldLayerKind::group ? std::optional{anchor.id} : anchor.parent_id;
    }
    if (assignment_selection().primary == owner) selected_layer_ = layer.id;
    next.push_back(std::move(layer)); lists.emplace_back(owner, std::move(next));
  }
  finish(editor_.fields.set_field_layer_lists(std::move(lists)));
}

QString AssignmentControls::layer_kind_label(core::FieldLayerKind kind) {
  switch (kind) {
    case core::FieldLayerKind::source: return QStringLiteral("Field");
    case core::FieldLayerKind::group: return QStringLiteral("Group");
    case core::FieldLayerKind::remap: return QStringLiteral("F-Curve Remap");
    case core::FieldLayerKind::rescale: return QStringLiteral("Rescale");
    case core::FieldLayerKind::math: return QStringLiteral("Math");
    case core::FieldLayerKind::clamp: return QStringLiteral("Clamp");
    case core::FieldLayerKind::invert: return QStringLiteral("Invert");
    case core::FieldLayerKind::echo: return QStringLiteral("Echo");
  }
  return {};
}

}  // namespace vecto::ui::windows
