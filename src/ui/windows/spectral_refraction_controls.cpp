#include "spectral_refraction_controls.hpp"
#include "spectral_light_selection.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "../field_menu_command.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
ui::NumericFieldSpec numeric_spec(const char* label, std::string_view field, bool light, double step) {
  ui::NumericFieldSpec spec{.accessible_name = QStringLiteral("Spectral Refraction ") + label,
      .decimals = 3, .step = step};
  if (light) {
    for (const auto& property : core::spectral_light_properties()) if (property.field == field) {
      spec.minimum = property.minimum; spec.maximum = property.maximum; return spec;
    }
  } else for (const auto& property : core::spectral_refraction_properties())
    if (property.id == "spectral_refraction." + std::string(field)) {
      spec.minimum = property.minimum; spec.maximum = property.maximum; return spec;
    }
  throw std::logic_error("Spectral Refraction numeric property is not registered");
}
core::EffectProperties properties(const core::SpectralRefractionPatch& patch) {
  core::EffectProperties result; result.spectral_refraction = patch; return result;
}
QWidget* paired_row(const char* name, QWidget* first, QWidget* second, QWidget* parent) {
  auto* row = new QWidget(parent); row->setObjectName(name);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  layout->addWidget(first, 1); layout->addWidget(second, 1);
  return row;
}
}
SpectralRefractionControls::SpectralRefractionControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed,
    QWidget* parent, bool compact)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName(compact ? "SpectralRefractionQuickControls" : "SpectralRefractionControls");
  setToolTip("Light positions, aperture and optical distances use the effect's stable local coordinates, independent of input bounds.");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = compact ? static_cast<QBoxLayout*>(new QHBoxLayout(this)) : new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(compact ? 10 : 5);
  layout_->setAlignment(compact ? Qt::AlignLeft : Qt::AlignTop);
  layout_->setSizeConstraint(QLayout::SetMinimumSize);
  if (compact) {
    // Match the Pencil context strip: one row of fixed-width shared controls.
    const auto add = [this](QWidget* field, int width) {
      field->setFixedWidth(width); layout_->addWidget(field);
    };
    add(light_selector(this), 112);
    add(light_number("Intensity", "intensity", &L::intensity, &LP::intensity, .01), 136);
    add(number("Distance", "distance", &S::distance, &P::distance, 1), 168);
    add(light_number("Width", "width", &L::width, &LP::width, 1), 148);
    add(light_number("Spread", "spread", &L::spread, &LP::spread, 1), 148);
    hide(); return;
  }
  const auto section = [this](const char* name, const char* title) {
    auto* body = new QWidget(this); body->setObjectName(name);
    auto* rows = new QVBoxLayout(body); rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(5); rows->setAlignment(Qt::AlignTop);
    auto* heading = new AttributeGroupTitle(QString::fromLatin1(title), body); heading->setObjectName("sectionTitle");
    rows->addWidget(heading); layout_->addWidget(body); return rows;
  };
  setup_lights(section("SpectralLightsSection", "Lights"));
  auto* beam = section("SpectralBeamSection", "Light / Beam");
  auto* incoming = light_toggle("Incoming beam", "show_incoming", &L::show_incoming, &LP::show_incoming);
  incoming->setToolTip("Show light before its first contact with the shape. Refracted and exiting light remain visible.");
  beam->addWidget(paired_row("SpectralLightVisibilityRow", light_toggle("Enabled", "enabled", &L::enabled, &LP::enabled), incoming, this));
  setup_color();
  beam->addWidget(paired_row("SpectralLightColorRow", color_, light_number("Intensity", "intensity", &L::intensity, &LP::intensity, .01), this));
  {
    auto* position = paired_row("SpectralLightPositionRow", light_number("X", "x", &L::x, &LP::x, 1),
        light_number("Y", "y", &L::y, &LP::y, 1), this);
    position->setToolTip("Light position in the effect's stable local coordinate system."); beam->addWidget(position);
  }
  auto* direction = light_number("Direction", "direction", &L::direction, &LP::direction, 1);
  auto* width = light_number("Width", "width", &L::width, &LP::width, 1);
  beam->addWidget(paired_row("SpectralLightDirectionRow", direction,
      light_number("Spread", "spread", &L::spread, &LP::spread, 1), this));
  beam->addWidget(width);
  auto* pulse = section("SpectralPulseSection", "Pulse");
  auto* enabled = light_toggle("Pulse", "pulse_enabled", &L::pulse_enabled, &LP::pulse_enabled);
  enabled->setToolTip("Limit the continuous beam to a finite pulse along its complete refracted or reflected path.");
  auto* travel = light_number("Travel", "travel", &L::travel, &LP::travel, 1);
  travel->setToolTip("Pulse tail distance from the emitter along the entire light path, in FX input units. Negative travel is allowed; the head is Travel + Length.");
  pulse->addWidget(paired_row("SpectralPulseTravelRow", enabled, travel, this));
  auto* length = light_number("Length", "length", &L::length, &LP::length, 1);
  length->setToolTip("Distance from the pulse tail to its head, in FX input units.");
  auto* fade = light_number("Fade", "fade", &L::fade, &LP::fade, 1);
  fade->setToolTip("End falloff in FX input units. Rendering limits fade to half the sampled pulse length; the authored value is retained.");
  pulse->addWidget(paired_row("SpectralPulseSizeRow", length, fade, this));
  auto* optics = section("SpectralOpticsSection", "Optics");
  optics->addWidget(mode_control());
  optics->addWidget(paired_row("SpectralRefractionRow", number("IOR", "ior", &S::ior, &P::ior, .01),
      number("Dispersion", "dispersion", &S::dispersion, &P::dispersion, .01), this));
  optics->addWidget(paired_row("SpectralOpticsRangeRow", number("Distance", "distance", &S::distance, &P::distance, 1),
      number("Alpha Threshold", "alpha_threshold", &S::alpha_threshold, &P::alpha_threshold, .01), this));
  hide();
}
SpectralRefractionControls::~SpectralRefractionControls() {
  destroying_ = true;
  if (color_) color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool SpectralRefractionControls::gestureActive() const { return bool(gesture_); }
void SpectralRefractionControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture();
  if (gestureActive()) return;
  active_ = effect && effect->type == core::EffectType::spectral_refraction;
  setVisible(active_); if (active_) refresh();
}
auto SpectralRefractionControls::targets(bool light_only) const -> Entries {
  Entries result;
  auto selection = gesture_ ? gesture_.effects() : selected_(core::EffectType::spectral_refraction);
  if (!gesture_) if (const auto primary = editor_.session.selected_effect()) {
    const auto at = std::ranges::find(selection, *primary);
    if (at != selection.end()) std::rotate(selection.begin(), at, at + 1);
  }
  std::optional<std::size_t> selected_index;
  std::size_t light_count{};
  bool has_source{};
  for (const auto& target : selection) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == target; })) continue;
    const auto* effects = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto at = std::ranges::find(*effects, target.effect, &core::EffectEntry::id);
    if (at == effects->end() || at->type != core::EffectType::spectral_refraction) continue;
    if (!has_source) {
      selected_index = spectral_light_index(*this, editor_, *at);
      light_count = at->spectral_refraction.lights.size();
      has_source = true;
    }
    auto index = at->spectral_refraction.lights.size() == light_count ? selected_index : std::nullopt;
    if (gesture_) {
      // A live edit owns its component UUIDs, even if another retained surface changes navigation.
      index.reset();
      const auto frozen = std::ranges::find(gesture_start_, target, &Target::selection);
      if (frozen != gesture_start_.end() && frozen->light) {
        const auto& lights = at->spectral_refraction.lights;
        const auto selected = std::ranges::find(lights, frozen->settings.lights[*frozen->light].id, &L::id);
        if (selected != lights.end()) index = std::size_t(selected - lights.begin());
      }
    }
    if (!light_only || index) result.push_back({target, at->spectral_refraction, index, spectral_effect_editable(editor_, target)});
  }
  return result;
}
bool SpectralRefractionControls::editable(const Entries& entries, bool light_only) {
  bool eligible{};
  for (const auto& entry : entries) if (!light_only || entry.light) {
    eligible = true;
    if (!entry.editable) return false;
  }
  return eligible;
}
std::vector<core::AnimationPropertyAddress> SpectralRefractionControls::addresses(std::string_view field, bool light) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_) for (const auto& target : targets(light)) {
    const auto name = light ? core::spectral_light_field(target.settings.lights[*target.light].id, field)
                            : "spectral_refraction." + std::string(field);
    result.push_back({target.selection.definition, core::effect_animation_property(target.selection.effect, name)});
  }
  return result;
}
void SpectralRefractionControls::bind(QWidget* field, std::string name, bool light) {
  field->setObjectName(QString::fromStdString("spectral_refraction." + std::string(light ? "light." : "") + name));
  bindings_.leading(editor_, field, {.animatable = true,
      .addresses = [this, name, light] { return addresses(name, light); }},
      [this] { refresh(); changed_(); }, failed_, this);
}
QWidget* SpectralRefractionControls::number(const char* label, const char* name, double S::* member,
    std::optional<double> P::* edit, double step) {
  auto* wrapper = ui::make_numeric_field(label, S{}.*member, numeric_spec(label, name, false, step), this);
  auto* field = wrapper->editor(); bind(field, name, false);
  updates_.push_back([field, member](const Entries& entries) {
    // Mode-dependent availability is sampled with values, never keyed into row lifetime.
    const bool refractive = member == &S::ior;
    field->setEnabled(editable(entries) && (!refractive || std::ranges::any_of(entries,
        [](const auto& entry) { return entry.settings.mode == core::SpectralInteraction::refraction; })));
    const auto first = entries.front().settings.*member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, edit](double value) {
    if (refreshing_) return; P patch; patch.*edit = value; stream(patch);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
QWidget* SpectralRefractionControls::light_number(const char* label, const char* name, double L::* member,
    std::optional<double> LP::* edit, double step) {
  auto* wrapper = ui::make_numeric_field(label, L{}.*member, numeric_spec(label, name, true, step), this);
  auto* field = wrapper->editor(); bind(field, name, true);
  updates_.push_back([field, member](const Entries& entries) {
    const auto& source = entries.front(); field->setEnabled(editable(entries, true));
    if (!source.light) return;
    const auto first = source.settings.lights[*source.light].*member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) {
      return t.light && t.settings.lights[*t.light].*member != first;
    }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, edit](double value) {
    if (refreshing_) return; P patch; patch.light = light_patch(); (*patch.light).*edit = value; stream(patch);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
auto SpectralRefractionControls::light_patch() const -> LP {
  const auto entries = targets(true);
  if (entries.empty()) return {};
  const auto& first = entries.front();
  return {.source_effect = first.selection.effect, .light = first.settings.lights[*first.light].id};
}
QComboBox* SpectralRefractionControls::light_selector(QWidget* parent) {
  lights_ = new QComboBox(parent); lights_->setObjectName("SpectralActiveLight");
  lights_->setAccessibleName("Active Spectral Refraction Light"); lights_->setMinimumWidth(100);
  lights_->setToolTip("Select an internal FX light. Compatible FX selections edit the same light slot; owners with different light counts are excluded from light edits.");
  connect(lights_, &QComboBox::activated, this, [this](int index) { change_light(index); });
  return lights_;
}
void SpectralRefractionControls::setup_lights(QVBoxLayout* rows) {
  auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  layout->addWidget(light_selector(row), 1);
  add_ = new QPushButton("Add", row); add_->setObjectName("SpectralAddLight"); add_->setAccessibleName("Add Spectral Light");
  remove_ = new QPushButton("Delete", row); remove_->setObjectName("SpectralDeleteLight"); remove_->setAccessibleName("Delete Spectral Light");
  layout->addWidget(add_); layout->addWidget(remove_);
  connect(add_, &QPushButton::clicked, this, [this] { edit_lights(true); });
  connect(remove_, &QPushButton::clicked, this, [this] { edit_lights(false); });
  rows->addWidget(row);
  bind_null_ = new QPushButton("Bind to Null", this); bind_null_->setObjectName("SpectralBindToNull");
  bind_null_->setAccessibleName("Bind Spectral Light to Null");
  bind_null_->setToolTip("Create a Null at the displayed light pose and link its position and rotation to this light. Select one FX and an active light.");
  rows->addWidget(bind_null_);
  connect(bind_null_, &QPushButton::clicked, this, [this] {
    ui::run_field_menu_command(bind_null_, this, [this] { bind_light_to_null(); });
  });
}
QWidget* SpectralRefractionControls::mode_control() {
  auto* field = new QComboBox(this);
  field->setAccessibleName("Spectral Refraction Mode");
  field->addItem("Refraction", int(core::SpectralInteraction::refraction));
  field->addItem("Reflection", int(core::SpectralInteraction::reflection));
  field->setToolTip("Refraction bends light using IOR. Reflection is an ordinary mirror at zero Dispersion; increasing Dispersion fans wavelengths on the reflected side. IOR applies only to Refraction.");
  bind_combo_default(field, field->findData(int(S{}.mode))); bind(field, "mode", false);
  updates_.push_back([field](const Entries& entries) {
    field->setEnabled(editable(entries)); const auto first = entries.front().settings.mode;
    set_combo_mixed(*field, std::ranges::any_of(entries, [&](const auto& target) { return target.settings.mode != first; }),
        field->findData(int(first)), "Multiple Spectral interaction modes");
  });
  connect(field, &QComboBox::activated, this, [this, field](int index) {
    if (refreshing_ || index < 0) return;
    P patch; patch.mode = core::SpectralInteraction(field->itemData(index).toInt()); apply(patch);
  });
  auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  auto* label = new QLabel("Mode", row); label->setBuddy(field);
  layout->addWidget(label); layout->addWidget(field, 1); return row;
}
QWidget* SpectralRefractionControls::light_toggle(const char* label, const char* name,
    bool L::* member, std::optional<bool> LP::* edit) {
  auto* field = new MixedStateCheckBox(label, this, L{}.*member);
  field->setAccessibleName(QStringLiteral("Spectral Light ") + label); bind(field, name, true);
  updates_.push_back([field, member](const Entries& entries) {
    const auto& source = entries.front(); field->setEnabled(editable(entries, true));
    if (!source.light) return;
    const bool first = source.settings.lights[*source.light].*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.light && t.settings.lights[*t.light].*member != first; });
    const QSignalBlocker blocker(field); field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(field, &QCheckBox::checkStateChanged, this, [this, edit](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return;
    P patch; patch.light = light_patch(); (*patch.light).*edit = value == Qt::Checked; apply(patch);
  });
  return field;
}
void SpectralRefractionControls::setup_color() {
  color_ = new CompactAppearanceColorControl("Light Color", false,
      {[this] { return begin(true); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this, L{}.color, true);
  color_->setObjectName("spectral_refraction.light.color"); color_->setStableSamplingSource(true);
  color_->configureAnimation(editor_, [this] { return addresses("color", true); }, [this] { refresh(); changed_(); }, failed_);
  color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("color", true)); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.); picker_sample_.clear();
    if (gesture_.check(result)) previewed_();
  });
  color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
}
bool SpectralRefractionControls::can_bind_light(const Entries& entries) const {
  const auto primary = editor_.session.selected_effect();
  return entries.size() == 1 && entries.front().light && editable(entries, true) &&
      primary && *primary == entries.front().selection && selected_(core::EffectType::spectral_refraction).size() == 1;
}
void SpectralRefractionControls::bind_light_to_null() {
  const QPointer<SpectralRefractionControls> guard(this);
  bool finished = true;
  gesture_.commit([this, &finished](const core::ActionResult& result) { finished = result.ok; finish(result); });
  if (!guard || !finished) return;
  color_->cancelEditing(); if (!guard) return;
  const auto entries = targets();
  if (!can_bind_light(entries)) return;
  const auto& target = entries.front();
  const auto result = editor_.effects.bind_spectral_light_to_null(target.selection, target.settings.lights[*target.light].id);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  if (guard) { refresh(); changed_(); }
}
void SpectralRefractionControls::change_light(int index) {
  if (refreshing_ || index < 0) return;
  gesture_.commit();
  const auto entries = targets();
  if (entries.empty() || std::size_t(index) >= entries.front().settings.lights.size()) return;
  for (const auto& target : entries)
    if (target.settings.lights.size() == entries.front().settings.lights.size())
      select_spectral_light(*this, editor_, target.selection.effect, target.settings.lights[std::size_t(index)].id);
  refresh(); changed_();
}
void SpectralRefractionControls::edit_lights(bool add) {
  gesture_.commit();
  const auto entries = targets(); if (!editable(entries, !add)) return;
  auto result = editor_.session.begin_transaction(add ? "Add Spectral Light" : "Delete Spectral Light");
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
  std::vector<std::pair<core::Uuid, core::Uuid>> selected;
  for (const auto& target : entries) {
    const auto* effects = editor_.session.document().effects.effect_entries(target.selection.definition);
    if (!effects) continue;
    const auto effect = std::ranges::find(*effects, target.selection.effect, &core::EffectEntry::id);
    if (effect == effects->end()) continue;
    auto lights = effect->spectral_refraction.lights; // Authored values only, including animated companions.
    if (add) { lights.emplace_back(); selected.emplace_back(effect->id, lights.back().id); }
    else {
      if (!target.light) continue;
      const auto id = target.settings.lights[*target.light].id;
      std::erase_if(lights, [&](const auto& light) { return light.id == id; });
    }
    P patch; patch.lights = std::move(lights);
    result = editor_.effects.set_effect_properties({target.selection}, properties(patch));
    if (!result.ok) break;
  }
  if (result.ok) result = editor_.session.commit_transaction(); else (void)editor_.session.cancel_transaction();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else for (const auto& [effect, light] : selected) select_spectral_light(*this, editor_, effect, light);
  refresh(); changed_();
}
void SpectralRefractionControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release(); gesture_start_.clear(); picker_sample_.clear();
  color_->cancelEditing();
}
bool SpectralRefractionControls::begin(bool light) {
  release_stale_gesture();
  if (!editable(targets(light), light)) return false;
  return gesture_.begin_effects("Edit Spectral Refraction", [this, light]() -> const Entries& { return gesture_start_ = targets(light); });
}
bool SpectralRefractionControls::stream(const P& patch) {
  if (refreshing_ || !begin(patch.light.has_value()) || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties(patch)))) return false;
  previewed_(); return true;
}
void SpectralRefractionControls::apply(const P& patch) {
  if (refreshing_) return;
  gesture_.commit(); if (stream(patch)) gesture_.commit();
}
void SpectralRefractionControls::preview_color(core::Color value, bool rgb_only) {
  if (!begin(true)) return;
  std::vector<core::AnimationSample> values;
  for (const auto& target : targets(true)) {
    const auto& light = target.settings.lights[*target.light];
    auto color = value; if (rgb_only) color.alpha = light.color.alpha;
    values.push_back({{}, target.selection.definition,
        core::effect_animation_property(target.selection.effect, core::spectral_light_field(light.id, "color")), color});
  }
  if (gesture_.check(editor_.colors.edit_color_values(values, "Edit Spectral Light Color"))) previewed_();
}
void SpectralRefractionControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void SpectralRefractionControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  refreshing_ = true;
  const auto& first = entries.front();
  const QSignalBlocker blocker(lights_);
  bool same = lights_->count() == int(first.settings.lights.size());
  for (int i = 0; same && i < lights_->count(); ++i)
    same = lights_->itemData(i).toString().toStdString() == first.settings.lights[std::size_t(i)].id.text();
  if (!same) {
    lights_->clear();
    for (std::size_t i = 0; i < first.settings.lights.size(); ++i)
      lights_->addItem(QStringLiteral("Light %1").arg(qulonglong(i + 1)), QString::fromStdString(first.settings.lights[i].id.text()));
  }
  lights_->setCurrentIndex(first.light ? int(*first.light) : -1);
  if (add_) add_->setEnabled(editable(entries) && std::ranges::all_of(entries, [](const auto& t) { return t.settings.lights.size() < core::kMaximumSpectralLights; }));
  if (remove_) remove_->setEnabled(editable(entries, true));
  if (bind_null_) bind_null_->setEnabled(can_bind_light(entries));
  for (const auto& update : updates_) update(entries);
  if (color_) color_->setEnabled(editable(entries, true));
  if (color_ && first.light) {
    const auto color = first.settings.lights[*first.light].color;
    color_->setColor(color);
    color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.light && t.settings.lights[*t.light].color != color; }));
  }
  bindings_.refresh(); refreshing_ = false;
}
void SpectralRefractionControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& target : targets()) { structure.push_back(target.selection.definition.text()); structure.push_back(target.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
}
}
