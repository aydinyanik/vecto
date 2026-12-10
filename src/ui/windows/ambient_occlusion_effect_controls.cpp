#include "ambient_occlusion_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "control_default_values.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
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
constexpr auto kType = core::EffectType::ambient_occlusion;
}

AmbientOcclusionEffectControls::AmbientOcclusionEffectControls(core::EditorServices& editor,
    SelectionProvider selected, std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("AmbientOcclusionEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);

  // Height: which channel is the height map and how tall white stands.
  layout_->addWidget(source());
  layout_->addWidget(number(core::kAmbientOcclusionParameters[0], 1, {}, 1));
  // Occlusion: how far the horizon search reaches, how finely and how strongly.
  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Occlusion"), this));
  auto* reach = number(core::kAmbientOcclusionParameters[1], 1, {}, 1);
  auto* rays = directions();
  layout_->addWidget(reach);
  layout_->addWidget(rays);
  pair_property_rows(layout_, reach, rays);
  auto* falloff = number(core::kAmbientOcclusionParameters[2], 100, QStringLiteral(" %"), 1);
  auto* intensity = number(core::kAmbientOcclusionParameters[3], 100, QStringLiteral(" %"), 1);
  layout_->addWidget(falloff);
  layout_->addWidget(intensity);
  pair_property_rows(layout_, falloff, intensity);
  hide();
}

AmbientOcclusionEffectControls::~AmbientOcclusionEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool AmbientOcclusionEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void AmbientOcclusionEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == kType;
  setVisible(active_);
  if (active_) refresh();
}

auto AmbientOcclusionEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(kType)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == kType) result.push_back({t, found->ambient_occlusion});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> AmbientOcclusionEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (!active_) return result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}

void AmbientOcclusionEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); },
      .property = id}, [this] { refresh(); changed_(); }, failed_, this);
}

core::EffectProperties AmbientOcclusionEffectControls::patch(const P& value) {
  core::EffectProperties result;
  result.ambient_occlusion = value;
  return result;
}

QWidget* AmbientOcclusionEffectControls::source() {
  auto* field = new QComboBox(this);
  for (const auto choice : core::kNormalMapSourceLabels) field->addItem(text(choice));
  field->setAccessibleName(QStringLiteral("Ambient Occlusion Source Channel"));
  field->setPlaceholderText(QString(QChar(0x2014)));
  bind(field, "ambient_occlusion.source");
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().settings.source;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.source != first; });
    const QSignalBlocker blocker(field);
    field->setProperty("vectoMixed", mixed);
    field->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (refreshing_ || value < 0) return;
    P p;
    p.source = static_cast<core::NormalMapSource>(value);
    apply(patch(p));
  });
  bind_property_default(field, S{}.source, [this](core::NormalMapSource value) {
    P p;
    p.source = value;
    apply(patch(p));
  });
  auto* widget = new QWidget(this);
  auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* caption = new QLabel(QStringLiteral("Source Channel"), widget);
  caption->setBuddy(field);
  layout->addWidget(caption);
  layout->addWidget(field, 1);
  return widget;
}

QWidget* AmbientOcclusionEffectControls::number(const core::AmbientOcclusionParameter& spec, double display_scale,
                                                const QString& suffix, int decimals) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, S{}.*spec.member * display_scale,
      {.accessible_name = QStringLiteral("Ambient Occlusion ") + label, .minimum = spec.minimum * display_scale,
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

QWidget* AmbientOcclusionEffectControls::directions() {
  auto* wrapper = ui::make_numeric_field(QStringLiteral("Directions"), S{}.directions,
      {.accessible_name = QStringLiteral("Ambient Occlusion Directions"),
       .minimum = double(core::kAmbientOcclusionMinDirections),
       .maximum = double(core::kAmbientOcclusionMaxDirections), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor();
  bind(field, std::string(core::kAmbientOcclusionDirectionsProperty));
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().settings.directions;
    set_numeric_mixed(*field,
        std::ranges::any_of(entries, [&](const auto& t) { return t.settings.directions != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    P p;
    p.directions = std::clamp(int(std::lround(value)), core::kAmbientOcclusionMinDirections,
        core::kAmbientOcclusionMaxDirections);
    stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}

bool AmbientOcclusionEffectControls::begin() {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  return gesture_.begin_effects("Edit Ambient Occlusion",
      [this]() -> const Entries& { return gesture_start_ = targets(); });
}

bool AmbientOcclusionEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p)))
    return false;
  previewed_();
  return true;
}

void AmbientOcclusionEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}

void AmbientOcclusionEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void AmbientOcclusionEffectControls::refresh_values() {
  const auto entries = targets();
  if (entries.empty()) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
  refreshing_ = previous;
}

void AmbientOcclusionEffectControls::refresh() {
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
