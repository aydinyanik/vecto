#include "flood_fill_effect_controls.hpp"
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
#include <string>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
const core::FloodFillParameter& parameter(std::string_view property) {
  return *std::ranges::find(core::kFloodFillParameters, property, &core::FloodFillParameter::property);
}
}

FloodFillEffectControls::FloodFillEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("FloodFillEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);

  // Islands: which pixels form a shape, and which shapes count.
  layout_->addWidget(combo(QStringLiteral("Islands"), "flood_fill.islands", &S::islands, &P::islands,
      core::kFloodFillIslandsLabels));
  auto* source = combo(QStringLiteral("Source Channel"), "flood_fill.source", &S::source, &P::source,
      core::kNormalMapSourceLabels);
  layout_->addWidget(source);
  show_when_used(source, "flood_fill.source");
  auto* threshold = number(parameter("flood_fill.threshold"), 100, QStringLiteral(" %"), 1);
  layout_->addWidget(threshold);
  show_when_used(threshold, "flood_fill.threshold");
  auto* tolerance = number(parameter("flood_fill.color_tolerance"), 100, QStringLiteral(" %"), 1);
  layout_->addWidget(tolerance);
  show_when_used(tolerance, "flood_fill.color_tolerance");
  layout_->addWidget(number(parameter("flood_fill.minimum_area"), 1, {}, 1));
  // Output: the value each island gets.
  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Output"), this));
  layout_->addWidget(combo(QStringLiteral("Output"), "flood_fill.output", &S::output, &P::output,
      core::kFloodFillOutputLabels));
  auto* angle = number(parameter("flood_fill.angle"), 1, QStringLiteral("°"), 1);
  auto* variation = number(parameter("flood_fill.angle_variation"), 1, QStringLiteral("°"), 1);
  layout_->addWidget(angle);
  layout_->addWidget(variation);
  pair_property_rows(layout_, angle, variation);
  show_when_used(angle, "flood_fill.angle");
  show_when_used(variation, "flood_fill.angle_variation");
  layout_->addWidget(seed());
  hide();
}

FloodFillEffectControls::~FloodFillEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool FloodFillEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void FloodFillEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::flood_fill;
  setVisible(active_);
  if (active_) refresh();
}

auto FloodFillEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::flood_fill)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::flood_fill)
      result.push_back({t, found->flood_fill});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> FloodFillEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (!active_) return result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}

void FloodFillEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); },
      .property = id}, [this] { refresh(); changed_(); }, failed_, this);
}

core::EffectProperties FloodFillEffectControls::patch(const P& value) {
  core::EffectProperties result;
  result.flood_fill = value;
  return result;
}

QWidget* FloodFillEffectControls::row(const QString& label, QWidget* field) {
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

void FloodFillEffectControls::show_when_used(QWidget* widget, std::string_view property) {
  updates_.push_back([widget, property](const Entries& entries) {
    widget->setVisible(std::ranges::any_of(entries, [&](const auto& t) {
      return core::flood_fill_parameter_applies(t.settings, property);
    }));
  });
}

template <class T>
QWidget* FloodFillEffectControls::combo(const QString& label, const char* property, T S::*member,
                                        std::optional<T> P::*edit, std::span<const std::string_view> choices) {
  auto* field = new QComboBox(this);
  for (const auto choice : choices) field->addItem(text(choice));
  field->setAccessibleName(QStringLiteral("Flood Fill ") + label);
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

QWidget* FloodFillEffectControls::number(const core::FloodFillParameter& spec, double display_scale,
                                         const QString& suffix, int decimals) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, S{}.*spec.member * display_scale,
      {.accessible_name = QStringLiteral("Flood Fill ") + label, .minimum = spec.minimum * display_scale,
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

QWidget* FloodFillEffectControls::seed() {
  auto* wrapper = ui::make_numeric_field(QStringLiteral("Seed"), 0,
      {.accessible_name = QStringLiteral("Flood Fill Seed"), .minimum = 0,
       .maximum = double(core::kFloodFillMaxSeed), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor();
  bind(field, std::string(core::kFloodFillSeedProperty));
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().settings.seed;
    set_numeric_mixed(*field,
        std::ranges::any_of(entries, [&](const auto& t) { return t.settings.seed != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    P p;
    p.seed = int(std::clamp(std::round(value), 0.0, double(core::kFloodFillMaxSeed)));
    stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}

bool FloodFillEffectControls::begin() {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  return gesture_.begin_effects("Edit Flood Fill", [this]() -> const Entries& { return gesture_start_ = targets(); });
}

bool FloodFillEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p)))
    return false;
  previewed_();
  return true;
}

void FloodFillEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}

void FloodFillEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void FloodFillEffectControls::refresh_values() {
  const auto entries = targets();
  if (entries.empty()) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
  refreshing_ = previous;
}

void FloodFillEffectControls::refresh() {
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
