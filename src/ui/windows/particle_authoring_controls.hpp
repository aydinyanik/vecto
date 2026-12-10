#pragma once
#include "mixed_value_widgets.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/property_commands.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "object_reference_picker.hpp"
#include "attribute_group_header.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include <QtCore/QTimer>
#include <QtCore/QSignalBlocker>
#include <QtCore/QStringList>
#include <QtWidgets/QPushButton>
#include <set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
// Collection topology is structural; every editable row uses its owner's UUID.
// Ordinals are used only to pair compatible rows during simultaneous editing.
class ParticleAuthoringControls final : public QWidget {
 public:
  using Addresses = std::vector<core::AnimationPropertyAddress>;
  static void pack_direction_controls(QFormLayout& form, QWidget& body) {
    std::array<QWidget*, 3> fields{};
    for (std::size_t i = 0; i < fields.size(); ++i)
      fields[i] = body.findChild<QWidget*>(QStringLiteral("GenerateField_particle.direction_") + QChar("xyz"[i]));
    if (std::ranges::any_of(fields, [](auto* field) { return !field; })) return;
    int row{}; QFormLayout::ItemRole role{}; form.getWidgetPosition(fields.front(), &row, &role);
    if (row < 0) return;
    auto* axes = new QWidget(&body); auto* layout = new QHBoxLayout(axes);
    axes->setObjectName(QStringLiteral("ParticleDirectionAxes"));
    layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
    for (auto* field : fields) {
      const auto taken = form.takeRow(field);
      delete taken.labelItem; delete taken.fieldItem;
      layout->addWidget(field);
    }
    form.insertRow(row, axes);
  }
  ParticleAuthoringControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void()> preview, std::function<void(QString)> failed,
      std::function<std::optional<core::Uuid>(QPoint)> picker, QWidget* parent)
      : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
        failed_(std::move(failed)), picker_(std::move(picker)),
        gesture_(editor_, failed_, [this](const auto& result) {
          if (!result.ok) failed_(QString::fromStdString(result.message));
          QTimer::singleShot(0, this, [this] { refresh(); changed_(); });
        }) {
    setObjectName(QStringLiteral("ParticleAuthoringControls"));
    form_ = new QFormLayout(this);
    form_->setContentsMargins(0, 0, 0, 0); form_->setAlignment(Qt::AlignTop);
    form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form_->setSizeConstraint(QLayout::SetMinimumSize);
  }

  void refresh() {
    if (gesture_ && editor_.session.transaction_active()) return;
    gesture_.release();
    std::vector<core::Uuid> targets;
    std::vector<std::string> structure;
    for (const auto& owner : editor_.session.inspected_selection().ordered) {
      const auto* generate = editor_.session.document().find_generate_modifier(owner);
      if (!generate || generate->kind != core::GenerateModifierKind::particle_system) continue;
      targets.push_back(owner);
      const auto& p = generate->particles;
      structure.push_back(owner.text());
      for (const auto& source : p.emitters) structure.push_back("emitter/" + source.text() + name(source).toStdString());
      for (const auto& burst : p.bursts) structure.push_back("burst/" + burst.id.text());
      structure.push_back(p.prototypes ? p.prototypes->text() : "no-prototypes");
      for (const auto& candidate : candidates(editor_.session.document(), p)) structure.push_back("candidate/" + candidate.text() + name(candidate).toStdString());
    }
    targets_ = std::move(targets);
    if (refresh_.update(editor_, {}, std::move(structure), true)) { keys_.refresh(); return; }
    keys_ = {};
    while (auto* item = form_->takeAt(0)) {
      if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
      delete item;
    }
    if (targets_.empty()) return;
    graph_owners_.clear();
    for (const auto& owner : targets_) {
      const auto* object = editor_.session.document().object_of(owner);
      if (!object) continue;
      for (const auto& graph : object->node_graphs) if (graph.enabled) {
        const auto expanded = core::expand_node_graph(editor_.session.document(), {owner, graph.id}, graph);
        if (std::ranges::any_of(expanded.graph.nodes, [](const auto& node) {
              return node.kind == core::PropertyGraphNodeKind::output_particles;
            })) graph_owners_.insert(owner.text());
      }
    }
    auto* diagnostic = new QLabel(this); diagnostic->setWordWrap(true);
    diagnostic->setObjectName(QStringLiteral("ParticleRoleDiagnostics"));
    form_->addRow(diagnostic);
    refresh_.bind_sampled([this, diagnostic] { diagnostic->setText(diagnostics()); diagnostic->setVisible(!diagnostic->text().isEmpty()); });
    heading(QStringLiteral("Emitters"));
    auto* add_emitter = reference({}, QStringLiteral("Add Emitter"), [this](auto id) {
      if (id) finish(editor_.properties.set_properties({{"particle.emitter.add", id->text()}}, "Assign Particle Emitter"));
    });
    form_->addRow(QStringLiteral("Add Emitter"), add_emitter);
    std::size_t emitter_count = particles(targets_.front()).emitters.size();
    std::size_t burst_count = particles(targets_.front()).bursts.size();
    std::size_t prototype_count = candidates(editor_.session.document(), particles(targets_.front())).size();
    for (const auto& owner : targets_) {
      emitter_count = std::min(emitter_count, particles(owner).emitters.size());
      burst_count = std::min(burst_count, particles(owner).bursts.size());
      prototype_count = std::min(prototype_count, candidates(editor_.session.document(), particles(owner)).size());
    }
    for (std::size_t row = 0; row < emitter_count; ++row) {
      Addresses addresses;
      for (const auto& owner : targets_) addresses.push_back({owner, "particle.emitter." + particles(owner).emitters[row].text() + ".source"});
      auto* field = reference(particles(targets_.front()).emitters[row], QStringLiteral("Emitter %1").arg(static_cast<qulonglong>(row+1)),
          [this, addresses](auto id) { finish(editor_.properties.set_properties(edits(addresses, id ? id->text() : std::string{}), "Edit Particle Emitter")); });
      field->setMixed(std::ranges::any_of(targets_, [&](const auto& owner) { return particles(owner).emitters[row] != particles(targets_.front()).emitters[row]; }));
      form_->addRow(QStringLiteral("Emitter %1").arg(static_cast<qulonglong>(row+1)), field);
    }
    heading(QStringLiteral("Bursts"));
    auto* add = new QPushButton(QStringLiteral("Add Burst"), this); add->setObjectName(QStringLiteral("ParticleAddBurst"));
    connect(add, &QPushButton::clicked, this, [this] { finish(editor_.properties.set_properties({{"particle.burst.add", true}}, "Add Particle Burst")); });
    form_->addRow(add);
    for (std::size_t row = 0; row < burst_count; ++row) {
      const auto addresses = [&](std::string_view field) {
        Addresses result;
        for (const auto& owner : targets_) result.push_back({owner, core::particle_burst_property(particles(owner).bursts[row].id, field)});
        return result;
      };
      heading(QStringLiteral("Burst %1").arg(static_cast<qulonglong>(row+1)));
      number(QStringLiteral("Frame"), addresses("frame"), 0, -1000000, 1000000, false);
      number(QStringLiteral("Count"), addresses("count"), 100, 0, 10000000, true);
      toggle(QStringLiteral("Enabled"), addresses("enabled"));
      auto* remove = new QPushButton(QStringLiteral("Remove Burst"), this);
      remove->setObjectName(QStringLiteral("ParticleRemoveBurst_%1").arg(static_cast<qulonglong>(row)));
      remove->setToolTip(QStringLiteral("Remove this event from each selected system. Remove its animation tracks first if it is keyed."));
      connect(remove, &QPushButton::clicked, this, [this, ids = addresses("remove")] {
        finish(editor_.properties.set_properties(edits(ids, true), "Remove Particle Burst"));
      });
      form_->addRow(remove);
    }
    if (prototype_count) heading(QStringLiteral("Prototype Weights & Collision Sources"));
    for (std::size_t row = 0; row < prototype_count; ++row) {
      Addresses weights, proxies;
      for (const auto& owner : targets_) {
        const auto candidate = candidates(editor_.session.document(), particles(owner))[row];
        weights.push_back({owner, core::particle_prototype_property(candidate, "weight")});
        proxies.push_back({owner, core::particle_prototype_property(candidate, "collision_proxy")});
      }
      const auto candidate = candidates(editor_.session.document(), particles(targets_.front()))[row];
      heading(name(candidate));
      number(QStringLiteral("Weight"), weights, 1, 0, 1000000, false);
      auto* field = reference({}, QStringLiteral("Collision Source"), [this, proxies](auto id) {
        finish(editor_.properties.set_properties(edits(proxies, id ? id->text() : std::string{}), "Assign Particle Collision Source"));
      });
      field->setToolTip(QStringLiteral("A child shape or Group within this prototype. It becomes the compound collision source and is excluded from visible artwork. Clear uses the visual prototype."));
      refresh_.bind_sampled([this, field, proxies] {
        const auto read = [&](const auto& address) -> std::optional<core::Uuid> {
          const auto id = core::particle_component_identity(address.property, "particle.prototype.");
          const auto& p = particles(address.owner);
          const auto at = std::ranges::find(p.prototype_bindings, *id, &core::ParticlePrototypeBinding::prototype);
          return at == p.prototype_bindings.end() ? std::nullopt : at->collision_proxy;
        };
        const auto first = read(proxies.front());
        field->setReference(first); field->setMixed(std::ranges::any_of(proxies, [&](const auto& a) { return read(a) != first; }));
      });
      form_->addRow(QStringLiteral("Collision Source"), field);
    }
    keys_.refresh();
  }

 private:
  const core::ParticleIntent& particles(const core::Uuid& owner) const { return editor_.session.document().find_generate_modifier(owner)->particles; }
  static std::vector<core::Uuid> candidates(const core::Document& doc, const core::ParticleIntent& p) {
    std::vector<core::Uuid> result;
    if (const auto* group = p.prototypes ? doc.find_group(*p.prototypes) : nullptr)
      for (const auto& id : group->children) if (core::particle_vector_source(doc, id)) result.push_back(id);
    return result;
  }
  QString name(const core::Uuid& id) const {
    return editor_.session.document().contains_node(id) ? QString::fromStdString(std::string(editor_.session.document().name_of(id))) : QStringLiteral("Missing source");
  }
  void heading(QString text) { form_->addRow(new AttributeGroupTitle(std::move(text), this)); }
  void finish(const core::ActionResult& result) {
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else QTimer::singleShot(0, this, [this] { refresh(); changed_(); });
  }
  static std::vector<core::PropertyEdit> edits(const Addresses& addresses, const core::PropertyValue& value) {
    std::vector<core::PropertyEdit> result; std::set<std::string> seen;
    for (const auto& address : addresses) if (seen.insert(address.property).second) result.push_back({address.property, value});
    return result;
  }
  ObjectReferencePicker* reference(std::optional<core::Uuid> value, const QString& label,
      std::function<void(std::optional<core::Uuid>)> changed) {
    auto* field = new ObjectReferencePicker({std::move(changed), [this](const auto& id) { return name(id); }, picker_}, this);
    field->setObjectName(QStringLiteral("ParticleReference_") + label);
    field->setLabels(label, QStringLiteral("None"), QStringLiteral("Pick a vector source"), QStringLiteral("Clear assignment"));
    field->setAccessibleName(label); field->setDefaultValue(std::nullopt); field->setReference(value);
    return field;
  }
  void number(const QString& label, Addresses addresses, double default_value, double low, double high, bool integral) {
    auto* numeric = new ui::NumericField(label, default_value, this);
    auto* field = numeric->editor();
    field->setObjectName(QString::fromStdString(addresses.front().property)); field->setAccessibleName(label);
    field->setRange(low, high); field->setDecimals(integral ? 0 : 3);
    field->setSingleStep(1); field->setScrubStep(1); field->setScrubModifierSteps(integral ? 1 : .1, 10);
    field->setKeyboardTracking(false);
    const AuthoredControlBinding binding{.animatable = true, .label = label, .addresses = [addresses] { return addresses; }};
    if (auto* key = keys_.leading(editor_, field, binding, changed_, failed_, numeric)) numeric->setLeadingWidget(key);
    refresh_.bind_sampled([this, field, addresses] {
      if (gesture_) return;
      const QSignalBlocker blocker(field);
      show_component_numeric_mixed(*field, editor_.session.displayed_document(), addresses);
    });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); refresh(); });
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, addresses, integral](double value) {
      if (integral) value = std::round(value);
      if (gesture_.begin("Particle Component") && gesture_.check(editor_.properties.stream_properties(edits(addresses, value)))) preview_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    form_->addRow(numeric);
  }
  void toggle(const QString& label, Addresses addresses) {
    auto* field = new MixedStateCheckBox({}, this);
    field->setObjectName(QString::fromStdString(addresses.front().property)); field->setAccessibleName(label);
    initialize_property(field, true);
    refresh_.bind_sampled([this, field, addresses] {
      const auto& doc = editor_.session.displayed_document();
      const auto first = core::animation_base_value(doc, addresses.front().owner, addresses.front().property);
      const bool mixed = std::ranges::any_of(addresses, [&](const auto& a) { return core::animation_base_value(doc, a.owner, a.property) != first; });
      const QSignalBlocker blocker(field);
      field->setTristate(mixed); field->setCheckState(mixed ? Qt::PartiallyChecked : first && std::get<bool>(*first) ? Qt::Checked : Qt::Unchecked);
    });
    connect(field, &QCheckBox::clicked, this, [this, field, addresses] { finish(editor_.properties.set_properties(edits(addresses, field->isChecked()), "Particle Burst Enabled")); });
    form_->addRow(keys_.label(editor_, field, label, {.animatable = true, .label = label, .addresses = [addresses] { return addresses; }}, changed_, failed_, this), field);
  }
  QString diagnostics() const {
    QStringList messages;
    for (const auto& owner : targets_) {
      if (graph_owners_.contains(owner.text())) {
        messages << QStringLiteral("Particle Output graph inputs override inspector defaults.");
        continue;
      }
      const auto& p = particles(owner);
      const auto* generate = editor_.session.document().find_generate_modifier(owner);
      const bool nested_emitter = generate && std::ranges::any_of(generate->children, [&](const auto& child) {
        return child != p.prototypes && core::particle_vector_source(editor_.session.document(), child);
      });
      if (p.emitters.empty() && !nested_emitter) messages << QStringLiteral("Assign an emitter.");
      for (const auto& source : p.emitters) if (!editor_.session.document().contains_node(source)) messages << QStringLiteral("Missing emitter source.");
      if (p.prototypes && !editor_.session.document().find_group(*p.prototypes)) messages << QStringLiteral("Missing prototype collection.");
      else if (const auto* group = p.prototypes ? editor_.session.document().find_group(*p.prototypes) : nullptr;
               group && candidates(editor_.session.document(), p).size() != group->children.size())
        messages << QStringLiteral("Prototype collection contains unsupported artwork.");
      else if (candidates(editor_.session.document(), p).empty()) messages << QStringLiteral("Circle prototypes.");
      for (const auto& binding : p.prototype_bindings)
        if (binding.collision_proxy && !editor_.session.document().contains_node(*binding.collision_proxy)) messages << QStringLiteral("Missing collision source.");
      const auto* shown = editor_.session.displayed_document().find_generate_modifier(owner);
      if (!shown) continue;
      if (shown->particles.region == core::ParticleRegion::interior &&
          (shown->particles.direction == core::ParticleDirection::tangent || shown->particles.direction == core::ParticleDirection::curve_normal))
        messages << QStringLiteral("Interior emission needs Custom or Plane Normal direction.");
      if (shown->particles.dimension == core::ParticleDimension::planar && shown->particles.direction == core::ParticleDirection::plane_normal)
        messages << QStringLiteral("Plane Normal requires 3D particles.");
      if (shown->particles.selection == core::ParticleSelection::weighted) {
        const auto sources = candidates(editor_.session.displayed_document(), shown->particles);
        if (!sources.empty() && std::ranges::all_of(sources, [&](const auto& id) {
          const auto at = std::ranges::find(shown->particles.prototype_bindings, id, &core::ParticlePrototypeBinding::prototype);
          return at != shown->particles.prototype_bindings.end() && at->weight == 0;
        })) messages << QStringLiteral("No eligible prototype: all weights are zero.");
      }
    }
    messages.removeDuplicates(); return messages.join('\n');
  }
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  std::function<std::optional<core::Uuid>(QPoint)> picker_;
  EditGesture gesture_;
  QFormLayout* form_{};
  InspectorRefresh refresh_;
  AuthoredControlBindings keys_;
  std::vector<core::Uuid> targets_;
  std::set<std::string> graph_owners_;
};
} // namespace vecto::ui::windows
