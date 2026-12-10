#include "light_wrap_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "fx_source_picker.hpp"
#include "property_layout.hpp"
#include "spline_profile_editor.hpp"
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
const core::LightWrapProperty& spec_of(std::string_view id) {
  const auto properties = core::light_wrap_properties();
  return *std::ranges::find(properties, id, &core::LightWrapProperty::id);
}
}
LightWrapEffectControls::LightWrapEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("LightWrapEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  const auto object = [](const S& s) { return s.source == core::LightWrapSource::object; };
  const auto image = [](const S& s) { return s.source != core::LightWrapSource::solid_color; };
  const auto angled = [](const S& s) { return s.direction == core::LightWrapDirection::angle; };
  const auto toward = [](const S& s) { return s.direction == core::LightWrapDirection::toward_point; };
  const auto directional = [](const S& s) { return s.direction != core::LightWrapDirection::all_edges; };
  const auto band = [](const S& s) {
    return s.direction != core::LightWrapDirection::all_edges && s.shape == core::LightWrapShape::edge_band;
  };
  add(combo("Source", "light_wrap.source", &S::source, &P::source, core::light_wrap_source_labels));
  add(picker(false), object);
  add(full_backdrop(), image);
  // Source is the shared page title; Wrap, Color and Direction / Shape follow.
  add(new AttributeGroupTitle(QStringLiteral("Wrap"), this));
  auto* width = number(spec_of("light_wrap.width")); add(width);
  auto* intensity = number(spec_of("light_wrap.intensity")); add(intensity);
  pair_property_rows(layout_, width, intensity);
  for (const auto id : {"light_wrap.softness", "light_wrap.threshold", "light_wrap.threshold_softness"}) add(number(spec_of(id)), image);
  add(new AttributeGroupTitle(QStringLiteral("Color"), this));
  add(tint());
  for (const auto id : {"light_wrap.saturation", "light_wrap.line_protection"}) add(number(spec_of(id)));
  add(new AttributeGroupTitle(QStringLiteral("Direction / Shape"), this));
  add(combo("Direction", "light_wrap.direction", &S::direction, &P::direction, core::light_wrap_direction_labels));
  add(number(spec_of("light_wrap.angle")), angled);
  add(picker(true), toward);
  add(combo("Shape", "light_wrap.shape", &S::shape, &P::shape, core::light_wrap_shape_labels), directional);
  auto* spread = number(spec_of("light_wrap.spread")); add(spread, band);
  auto* band_count = bands(); add(band_count);
  pair_property_rows(layout_, spread, band_count);
  add(new QLabel("Falloff", this)); setup_falloff(); add(falloff_);
  hide();
}
LightWrapEffectControls::~LightWrapEffectControls() {
  destroying_ = true; if (tint_) tint_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool LightWrapEffectControls::gestureActive() const { return static_cast<bool>(gesture_) || (falloff_ && falloff_->gestureActive()); }
void LightWrapEffectControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture(); if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::light_wrap; setVisible(active_); if (active_) refresh();
}
auto LightWrapEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::light_wrap)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect); if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::light_wrap)
      result.push_back({t, found->light_wrap, found->light_wrap_source, found->light_wrap_point});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> LightWrapEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_) for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}
void LightWrapEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] { refresh(); changed_(); }, failed_, this);
}
core::EffectProperties LightWrapEffectControls::patch(const P& value) { core::EffectProperties p; p.light_wrap = value; return p; }
void LightWrapEffectControls::add(QWidget* widget, std::function<bool(const S&)> visible) {
  layout_->addWidget(widget); if (visible) visibility_.push_back({widget, std::move(visible)});
}
QWidget* LightWrapEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this); auto* layout = new QHBoxLayout(widget); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* caption = new QLabel(label, widget); caption->setBuddy(field); layout->addWidget(caption); layout->addWidget(field, 1); return widget;
}
QWidget* LightWrapEffectControls::number(const core::LightWrapProperty& spec) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value * spec.display_scale,
      {.accessible_name = QStringLiteral("Light Wrap ") + label, .minimum = spec.minimum * spec.display_scale,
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
QWidget* LightWrapEffectControls::bands() {
  auto* wrapper = ui::make_numeric_field("Bands", 0, {.accessible_name = QStringLiteral("Light Wrap Bands"),
      .minimum = 0, .maximum = double(core::kLightWrapMaxBands), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor(); bind(field, "light_wrap.bands");
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().settings.bands;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.bands != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return; P p; p.bands = std::clamp(int(std::lround(value)), 0, core::kLightWrapMaxBands); stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
QWidget* LightWrapEffectControls::full_backdrop() {
  auto* field = new MixedStateCheckBox("Full Backdrop", this, false); field->setAccessibleName("Light Wrap Full Backdrop");
  bind(field, "light_wrap.full_backdrop");
  updates_.push_back([field](const Entries& entries) {
    const bool first = entries.front().settings.full_backdrop;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.full_backdrop != first; });
    const QSignalBlocker blocker(field); field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(field, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return; P p; p.full_backdrop = value == Qt::Checked; apply(patch(p));
  });
  return field;
}
QWidget* LightWrapEffectControls::picker(bool point) {
  const auto id = point ? std::string("light_wrap.point_object") : std::string("light_wrap.source_object");
  const auto label = point ? QStringLiteral("Light Point") : QStringLiteral("Image / Object");
  auto* field = make_fx_source_picker(editor_, this, QString::fromStdString(id), label,
      point?&core::EffectProperties::light_wrap_point:&core::EffectProperties::light_wrap_source,
      [this](const auto& p) { apply(p); }, !point);
  bind(field, id);
  updates_.push_back([field, point](const Entries& entries) {
    const auto first = point ? entries.front().point : entries.front().source;
    field->setReference(first);
    field->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return (point ? t.point : t.source) != first; }));
  });
  return row(label, field);
}
QWidget* LightWrapEffectControls::tint() {
  tint_ = new CompactAppearanceColorControl("Tint", false,
      {[this] { return begin(); }, [this](core::Color value) { preview_tint(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this, S{}.tint, true);
  tint_->setObjectName("light_wrap.tint"); tint_->setStableSamplingSource(true);
  tint_->configureAnimation(editor_, [this] { return addresses("light_wrap.tint"); }, [this] { refresh(); changed_(); }, failed_);
  tint_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("light_wrap.tint")); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0); picker_sample_.clear();
    if (!gesture_.check(result)) return; refresh_values(); previewed_();
  });
  tint_->setSamplePreview([this](core::Color value) { preview_tint(value, true); });
  return tint_;
}
void LightWrapEffectControls::preview_tint(core::Color value, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = t.settings.tint.alpha;
    values.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, "light_wrap.tint"), value});
  }
  if (!gesture_.check(editor_.colors.edit_color_values(values, "Edit Light Wrap Tint"))) return;
  refresh_values(); previewed_();
}
std::vector<core::AnimationPropertyAddress> LightWrapEffectControls::point_addresses() const {
  std::vector<core::AnimationPropertyAddress> result; const auto entries = targets(); if (entries.empty()) return result;
  const auto& primary = entries.front().settings.falloff;
  for (const auto& id : falloff_->selected_point_ids()) {
    const auto found = std::ranges::find(primary, id, &core::SplineProfilePoint::id); if (found == primary.end()) continue;
    const auto index = std::size_t(found - primary.begin());
    for (const auto& t : entries) {
      const auto& profile = t.settings.falloff;
      const auto mapped = core::corresponding_profile_index(index, primary.size(), profile.size()); if (!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if (core::profile_animation_field_used(ID,*mapped,profile.size())) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,core::light_wrap_falloff_field(profile[*mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}
void LightWrapEffectControls::setup_falloff() {
  const auto apply_profile = [this](const std::vector<core::SplineProfilePoint>& points, bool whole) {
    const auto entries = targets(); if (entries.empty()) return core::ActionResult{false, "No selected Light Wrap filter"};
    std::vector<core::EffectSelection> selection; for (const auto& t : entries) selection.push_back(t.selection);
    core::EffectProperties p; p.light_wrap_falloff = core::LightWrapFalloffProperties{selection.front().effect, points, whole};
    return editor_.effects.set_effect_properties(selection, p, whole ? "Reset Light Wrap Falloff" : "Edit Light Wrap Falloff");
  };
  falloff_ = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::effect, {}, "Falloff", {}, 0, 1, {},
      [this](std::vector<core::Uuid>) { bindings_.refresh(); }, [this] { refresh(); changed_(); },
      [this] { bindings_.refresh(); previewed_(); }, failed_, this,
      [apply_profile](const auto& points, bool) { return apply_profile(points, false); });
  falloff_->setObjectName("light_wrap.falloff"); falloff_->setDefaultValue(core::default_light_wrap_falloff());
  falloff_->setRangePresentation(false, 0, "Edge Distance", "Strength");
  falloff_->setWholeProfileApplyCallback([apply_profile](const auto& points, bool) { return apply_profile(points, true); });
  falloff_->setGestureCallbacks({[this] { return begin(); }, [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }});
  bindings_.leading(editor_, falloff_, {.animatable = true, .label = "Falloff", .addresses = [this] { return point_addresses(); },
      .compound = true}, [this] { refresh(); changed_(); }, failed_, falloff_);
  updates_.push_back([this](const Entries& entries) {
    const auto& first = entries.front().settings.falloff; falloff_->setProfile(first);
    auto count = first.size(); bool endpoints_only{}, mixed{};
    for (const auto& t : entries) {
      const auto& next = t.settings.falloff; count = std::min(count, next.size()); endpoints_only |= first.size() != next.size();
      mixed |= !std::ranges::equal(first, next, [](const auto& a, const auto& b) {
        return a.position == b.position && a.value == b.value && a.in_handle == b.in_handle && a.out_handle == b.out_handle;
      });
    }
    falloff_->setCorrespondingPointCount(count, endpoints_only); falloff_->setProperty("vectoMixed", mixed);
  });
}
void LightWrapEffectControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release(); gesture_start_.clear(); picker_sample_.clear(); if (tint_) tint_->cancelEditing();
}
bool LightWrapEffectControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Light Wrap", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool LightWrapEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p))) return false;
  previewed_(); return true;
}
void LightWrapEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return; if (gesture_) gesture_.commit(); if (stream(p)) gesture_.commit();
}
void LightWrapEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return; refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void LightWrapEffectControls::refresh_values() {
  const auto entries = targets(); if (entries.empty()) return;
  const bool previous = refreshing_; refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  const auto first = entries.front().settings.tint; tint_->setColor(first);
  tint_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.tint != first; }));
  for (const auto& [widget, visible] : visibility_)
    widget->setVisible(std::ranges::all_of(entries, [&](const auto& t) { return visible(t.settings); }));
  bindings_.refresh(); refreshing_ = previous;
}
void LightWrapEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { if (!gestureActive()) refresh_values(); });
}
} // namespace vecto::ui::windows
