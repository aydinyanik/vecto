#include "tone_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "fx_source_picker.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
const core::ToneProperty& spec_of(std::string_view id) {
  const auto properties = core::tone_properties();
  return *std::ranges::find(properties, id, &core::ToneProperty::id);
}
}
ToneEffectControls::ToneEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("ToneEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  const auto source = [](const S& s) { return s.matte == core::ToneMatte::source; };
  const auto light = [](const S& s) { return s.matte == core::ToneMatte::light_direction; };
  const auto angled = [](const S& s) { return s.matte == core::ToneMatte::light_direction && s.direction == core::ToneLightDirection::angle; };
  const auto toward = [](const S& s) {
    return s.matte == core::ToneMatte::light_direction && s.direction == core::ToneLightDirection::toward_point;
  };
  // The page's first group title (Tone) comes from the shared FX settings shell.
  add(combo("Mode", "tone.mode", &S::mode, &P::mode, core::tone_mode_labels));
  add(number("tone.amount"));
  add(combo("Color Mode", "tone.color_mode", &S::color_mode, &P::color_mode, core::tone_color_mode_labels));
  add(color("Color", core::tone_color_slots()[0], false));
  for (const auto id : {"tone.hue_shift", "tone.saturation", "tone.lightness", "tone.line_protection"}) add(number(id));
  add(new AttributeGroupTitle(QStringLiteral("Matte"), this));
  add(combo("Matte", "tone.matte", &S::matte, &P::matte, core::tone_matte_labels));
  add(picker(false), source);
  add(combo("Channel", "tone.channel", &S::channel, &P::channel, core::tone_channel_labels), source);
  add(invert(), source);
  add(number("tone.expand"), source);
  add(combo("Direction", "tone.direction", &S::direction, &P::direction, core::tone_direction_labels), light);
  add(number("tone.angle"), angled);
  add(picker(true), toward);
  add(number("tone.depth"), light);
  add(number("tone.softness"));
  add(new AttributeGroupTitle(QStringLiteral("Shade Map"), this));
  add(pairs());
  add(number("tone.map_tolerance"), [](const S& s) { return s.shade_pairs > 0; });
  const auto color_slots = core::tone_color_slots();
  for (std::size_t i = 0; i < core::kToneShadePairs; ++i) {
    auto* row_widget = new QWidget(this); auto* layout = new QHBoxLayout(row_widget);
    layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
    layout->addWidget(color(QStringLiteral("Paint %1").arg(i + 1), color_slots[1 + 2 * i], true), 1);
    layout->addWidget(new QLabel(QString(QChar(0x2192)), row_widget));
    layout->addWidget(color(QStringLiteral("Shade %1").arg(i + 1), color_slots[2 + 2 * i], false), 1);
    add(row_widget, [i](const S& s) { return std::size_t(s.shade_pairs) > i; });
  }
  hide();
}
ToneEffectControls::~ToneEffectControls() {
  destroying_ = true; for (const auto& c : colors_) c.control->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool ToneEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void ToneEffectControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture(); if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::tone; setVisible(active_); if (active_) refresh();
}
auto ToneEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::tone)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect); if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::tone)
      result.push_back({t, found->tone, found->tone_matte_source, found->tone_light_point});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> ToneEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_) for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}
void ToneEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] { refresh(); changed_(); }, failed_, this);
}
core::EffectProperties ToneEffectControls::patch(const P& value) { core::EffectProperties p; p.tone = value; return p; }
void ToneEffectControls::add(QWidget* widget, std::function<bool(const S&)> visible) {
  layout_->addWidget(widget); if (visible) visibility_.push_back({widget, std::move(visible)});
}
QWidget* ToneEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this); auto* layout = new QHBoxLayout(widget); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* caption = new QLabel(label, widget); caption->setBuddy(field); layout->addWidget(caption); layout->addWidget(field, 1); return widget;
}
QWidget* ToneEffectControls::number(std::string_view id) {
  const auto& spec = spec_of(id);
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value * spec.display_scale,
      {.accessible_name = QStringLiteral("Tone ") + label, .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale, .decimals = 2, .step = 1, .suffix = text(spec.suffix)}, this);
  auto* field = wrapper->editor(); bind(field, std::string(spec.id));
  updates_.push_back([field, &spec](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
        first * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return; P p; p.*spec.patch = std::clamp(value / spec.display_scale, spec.minimum, spec.maximum); stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
QWidget* ToneEffectControls::pairs() {
  auto* wrapper = ui::make_numeric_field("Pairs", 0, {.accessible_name = QStringLiteral("Tone Shade Map Pairs"),
      .minimum = 0, .maximum = double(core::kToneShadePairs), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor(); bind(field, "tone.shade_pairs");
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().settings.shade_pairs;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.shade_pairs != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return; P p;
    p.shade_pairs = std::clamp<std::int32_t>(std::int32_t(std::lround(value)), 0, std::int32_t(core::kToneShadePairs)); stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
QWidget* ToneEffectControls::invert() {
  auto* field = new MixedStateCheckBox("Invert Matte", this, false); field->setAccessibleName("Tone Invert Matte");
  bind(field, "tone.invert_matte");
  updates_.push_back([field](const Entries& entries) {
    const bool first = entries.front().settings.invert_matte;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.invert_matte != first; });
    const QSignalBlocker blocker(field); field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(field, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return; P p; p.invert_matte = value == Qt::Checked; apply(patch(p));
  });
  return field;
}
QWidget* ToneEffectControls::picker(bool point) {
  const auto id = point ? std::string("tone.light_point") : std::string("tone.matte_source");
  const auto label = point ? QStringLiteral("Light Point") : QStringLiteral("Matte Source");
  auto* field = make_fx_source_picker(editor_, this, QString::fromStdString(id), label,
      point?&core::EffectProperties::tone_light_point:&core::EffectProperties::tone_matte_source,
      [this](const auto& p) { apply(p); }, !point);
  bind(field, id);
  updates_.push_back([field, point](const Entries& entries) {
    const auto first = point ? entries.front().point : entries.front().matte;
    field->setReference(first);
    field->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return (point ? t.point : t.matte) != first; }));
  });
  return row(label, field);
}
CompactAppearanceColorControl* ToneEffectControls::color(const QString& label, const core::ToneColorSlot& slot, bool sample_input) {
  auto* control = new CompactAppearanceColorControl(label, false,
      {[this] { return begin(); }, [this, &slot](core::Color value) { preview_color(slot, value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this, S{}.*slot.member, true);
  control->setObjectName(text(slot.id)); control->setStableSamplingSource(true);
  if (sample_input) {
    // Paint colors sample the artwork entering this Tone, before shading.
    control->setEffectInputSampling([this] {
      std::vector<core::EffectSelection> effects; for (const auto& t : targets()) effects.push_back(t.selection); return effects;
    });
  }
  control->configureAnimation(editor_, [this, &slot] { return addresses(slot.id); }, [this] { refresh(); changed_(); }, failed_);
  control->setPickerSamplingCallbacks([this, &slot] { picker_sample_.begin(editor_, addresses(slot.id)); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0); picker_sample_.clear();
    if (!gesture_.check(result)) return; refresh_values(); previewed_();
  });
  control->setSamplePreview([this, &slot](core::Color value) { preview_color(slot, value, true); });
  colors_.push_back({control, &slot});
  return control;
}
void ToneEffectControls::preview_color(const core::ToneColorSlot& slot, core::Color value, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = (t.settings.*slot.member).alpha;
    values.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, slot.id), value});
  }
  if (!gesture_.check(editor_.colors.edit_color_values(values, "Edit Tone Color"))) return;
  refresh_values(); previewed_();
}
void ToneEffectControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release(); gesture_start_.clear(); picker_sample_.clear(); for (const auto& c : colors_) c.control->cancelEditing();
}
bool ToneEffectControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Tone", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool ToneEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p))) return false;
  previewed_(); return true;
}
void ToneEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return; if (gesture_) gesture_.commit(); if (stream(p)) gesture_.commit();
}
void ToneEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return; refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void ToneEffectControls::refresh_values() {
  const auto entries = targets(); if (entries.empty()) return;
  const bool previous = refreshing_; refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  for (const auto& c : colors_) {
    const auto first = entries.front().settings.*c.slot->member; c.control->setColor(first);
    c.control->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*c.slot->member != first; }));
  }
  for (const auto& [widget, visible] : visibility_)
    widget->setVisible(std::ranges::all_of(entries, [&](const auto& t) { return visible(t.settings); }));
  bindings_.refresh(); refreshing_ = previous;
}
void ToneEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { if (!gestureActive()) refresh_values(); });
}
} // namespace vecto::ui::windows
