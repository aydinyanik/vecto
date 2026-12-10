#include "distance_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "control_default_values.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "spline_profile_editor.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
}

DistanceEffectControls::DistanceEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("DistanceEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);

  // Edge: where the Source Channel crosses Threshold.
  layout_->addWidget(combo(QStringLiteral("Source Channel"), "distance.source", &S::source, &P::source,
      core::kNormalMapSourceLabels));
  layout_->addWidget(number(core::kDistanceParameters[0], 100, QStringLiteral(" %"), 1));
  // Ramp: which side rises, how far and how it is shaped.
  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Ramp"), this));
  layout_->addWidget(combo(QStringLiteral("Side"), "distance.side", &S::side, &P::side, core::kDistanceSideLabels));
  auto* reach = number(core::kDistanceParameters[1], 1, {}, 1);
  auto* band_count = bands();
  layout_->addWidget(reach);
  layout_->addWidget(band_count);
  pair_property_rows(layout_, reach, band_count);
  layout_->addWidget(new QLabel(QStringLiteral("Falloff"), this));
  setup_falloff();
  layout_->addWidget(falloff_);
  hide();
}

DistanceEffectControls::~DistanceEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool DistanceEffectControls::gestureActive() const {
  return static_cast<bool>(gesture_) || (falloff_ && falloff_->gestureActive());
}

void DistanceEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::distance;
  setVisible(active_);
  if (active_) refresh();
}

auto DistanceEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::distance)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::distance) result.push_back({t, found->distance});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> DistanceEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (!active_) return result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}

void DistanceEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); },
      .property = id}, [this] { refresh(); changed_(); }, failed_, this);
}

core::EffectProperties DistanceEffectControls::patch(const P& value) {
  core::EffectProperties result;
  result.distance = value;
  return result;
}

QWidget* DistanceEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this);
  auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* caption = new QLabel(label, widget);
  caption->setBuddy(field);
  layout->addWidget(caption);
  layout->addWidget(field, 1);
  return widget;
}

template <class T>
QWidget* DistanceEffectControls::combo(const QString& label, const char* property, T S::*member,
                                       std::optional<T> P::*edit, std::span<const std::string_view> choices) {
  auto* field = new QComboBox(this);
  for (const auto choice : choices) field->addItem(text(choice));
  field->setAccessibleName(QStringLiteral("Distance ") + label);
  field->setPlaceholderText(QString(QChar(0x2014)));
  bind(field, property);
  updates_.push_back([field, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(field);
    field->setProperty("vectoMixed", mixed);
    field->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, edit](int value) {
    if (refreshing_ || value < 0) return;
    P p;
    p.*edit = static_cast<T>(value);
    apply(patch(p));
  });
  bind_property_default(field, S{}.*member, [this, edit](T value) {
    P p;
    p.*edit = value;
    apply(patch(p));
  });
  return row(label, field);
}

QWidget* DistanceEffectControls::number(const core::DistanceParameter& spec, double display_scale,
                                        const QString& suffix, int decimals) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, S{}.*spec.member * display_scale,
      {.accessible_name = QStringLiteral("Distance ") + label, .minimum = spec.minimum * display_scale,
       .maximum = spec.maximum * display_scale, .decimals = decimals, .step = 1, .suffix = suffix}, this);
  auto* field = wrapper->editor();
  bind(field, std::string(spec.property));
  updates_.push_back([field, &spec, display_scale](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    set_numeric_mixed(*field,
        std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
        first * display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec, display_scale](double value) {
    if (refreshing_) return;
    P p;
    p.*spec.patch = std::clamp(value / display_scale, spec.minimum, spec.maximum);
    stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}

QWidget* DistanceEffectControls::bands() {
  auto* wrapper = ui::make_numeric_field(QStringLiteral("Bands"), 0,
      {.accessible_name = QStringLiteral("Distance Bands"), .minimum = 0,
       .maximum = double(core::kDistanceMaxBands), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor();
  bind(field, std::string(core::kDistanceBandsProperty));
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().settings.bands;
    set_numeric_mixed(*field,
        std::ranges::any_of(entries, [&](const auto& t) { return t.settings.bands != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    P p;
    p.bands = std::clamp(int(std::lround(value)), 0, core::kDistanceMaxBands);
    stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}

std::vector<core::AnimationPropertyAddress> DistanceEffectControls::point_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto entries = targets();
  if (entries.empty()) return result;
  const auto& primary = entries.front().settings.falloff;
  for (const auto& id : falloff_->selected_point_ids()) {
    const auto found = std::ranges::find(primary, id, &core::SplineProfilePoint::id);
    if (found == primary.end()) continue;
    const auto index = std::size_t(found - primary.begin());
    for (const auto& t : entries) {
      const auto& profile = t.settings.falloff;
      const auto mapped = core::corresponding_profile_index(index, primary.size(), profile.size());
      if (!mapped) return {};
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH)                                              \
  if (core::profile_animation_field_used(ID, *mapped, profile.size()))                    \
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, \
        core::distance_falloff_field(profile[*mapped].id, ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}

void DistanceEffectControls::setup_falloff() {
  const auto apply_profile = [this](const std::vector<core::SplineProfilePoint>& points, bool whole) {
    const auto entries = targets();
    if (entries.empty()) return core::ActionResult{false, "No selected Distance filter"};
    std::vector<core::EffectSelection> selection;
    for (const auto& t : entries) selection.push_back(t.selection);
    core::EffectProperties p;
    p.distance_falloff = core::DistanceFalloffProperties{selection.front().effect, points, whole};
    return editor_.effects.set_effect_properties(selection, p, whole ? "Reset Distance Falloff" : "Edit Distance Falloff");
  };
  falloff_ = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::effect, {}, "Falloff", {}, 0, 1, {},
      [this](std::vector<core::Uuid>) { bindings_.refresh(); }, [this] { refresh(); changed_(); },
      [this] { bindings_.refresh(); previewed_(); }, failed_, this,
      [apply_profile](const auto& points, bool) { return apply_profile(points, false); });
  falloff_->setObjectName("distance.falloff");
  falloff_->setDefaultValue(linear_profile_default(0, 1));
  falloff_->setRangePresentation(false, 0, "Edge Distance", "Value");
  falloff_->setWholeProfileApplyCallback([apply_profile](const auto& points, bool) { return apply_profile(points, true); });
  falloff_->setGestureCallbacks({[this] { return begin(); }, [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }});
  bindings_.leading(editor_, falloff_, {.animatable = true, .label = "Falloff",
      .addresses = [this] { return point_addresses(); }, .compound = true},
      [this] { refresh(); changed_(); }, failed_, falloff_);
  updates_.push_back([this](const Entries& entries) {
    const auto& first = entries.front().settings.falloff;
    falloff_->setProfile(first);
    auto count = first.size();
    bool endpoints_only{}, mixed{};
    for (const auto& t : entries) {
      const auto& next = t.settings.falloff;
      count = std::min(count, next.size());
      endpoints_only |= first.size() != next.size();
      mixed |= !std::ranges::equal(first, next, [](const auto& a, const auto& b) {
        return a.position == b.position && a.value == b.value && a.in_handle == b.in_handle &&
            a.out_handle == b.out_handle;
      });
    }
    falloff_->setCorrespondingPointCount(count, endpoints_only);
    falloff_->setProperty("vectoMixed", mixed);
  });
}

bool DistanceEffectControls::begin() {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  return gesture_.begin_effects("Edit Distance", [this]() -> const Entries& { return gesture_start_ = targets(); });
}

bool DistanceEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p)))
    return false;
  previewed_();
  return true;
}

void DistanceEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}

void DistanceEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void DistanceEffectControls::refresh_values() {
  const auto entries = targets();
  if (entries.empty()) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
  refreshing_ = previous;
}

void DistanceEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true))
    refresh_.bind_sampled([this] { if (!gestureActive()) refresh_values(); });
}
} // namespace vecto::ui::windows
