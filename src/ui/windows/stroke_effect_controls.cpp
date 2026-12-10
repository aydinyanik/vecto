#include "stroke_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "object_reference_picker.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
namespace {
constexpr const char* kSizeTip =
    "Width of the stroke band in local units, measured from the silhouette edge. Zero draws no stroke. "
    "Supports spatial Fields, so the width can vary across the artwork.";
constexpr const char* kPositionTip =
    "Where the band sits: Outside the silhouette (drawn behind the artwork), Inside it (clipped to the "
    "artwork), or Centered on the edge. Steps when animated.";
constexpr const char* kFillTip =
    "What fills the stroke: a solid Color, the Gradient ramp below, or a Pattern object repeated along "
    "the band. Steps when animated.";
constexpr const char* kColorTip =
    "Stroke color, red by default. Click to open the picker or drag to sample. Alpha fades the stroke.";
constexpr const char* kStyleTip =
    "How the gradient runs: Linear, Radial, Angle, Reflected or Diamond across the artwork's bounds, or "
    "Shape Burst across the stroke width (inner side to outer side). Steps when animated.";
constexpr const char* kReverseTip = "Runs the gradient ramp from its end to its start. Steps when animated.";
constexpr const char* kAngleTip =
    "Direction of the Linear, Reflected, Angle and Diamond gradients in degrees, turning +x toward +y. "
    "Ignored by Shape Burst. Supports spatial Fields.";
constexpr const char* kScaleTip =
    "Gradient length relative to the artwork's bounds: 100% spans them once. Ignored by Shape Burst. "
    "Supports spatial Fields.";
constexpr const char* kPatternTip =
    "Pattern object whose tile fills the stroke. Edits to the Pattern or its children update the stroke. "
    "Without a Pattern the stroke draws nothing.";
constexpr const char* kPatternScaleTip =
    "Size of the pattern tile in percent, around the artwork's center. Supports spatial Fields.";
constexpr const char* kPatternAngleTip =
    "Rotation of the pattern in degrees around the artwork's center, turning +x toward +y. Supports "
    "spatial Fields.";

const core::StrokeFxParameter& parameter(std::string_view property) {
  for (const auto& spec : core::kStrokeFxParameters)
    if (spec.property == property) return spec;
  return core::kStrokeFxParameters.front();
}
bool any_fill(const auto& entries, core::StrokeFxFill fill) {
  return std::ranges::any_of(entries, [fill](const auto& t) { return t.settings.fill == fill; });
}
} // namespace

StrokeEffectControls::StrokeEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("StrokeEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);

  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Structure"), this));
  auto* size = add_number(parameter("stroke.size"), kSizeTip, "");
  auto* position = add_choice("stroke.position", QStringLiteral("Position"),
      core::stroke_fx_enum_labels<core::StrokeFxPosition>, &core::StrokeFxSettings::position,
      &core::StrokeFxPatch::position, kPositionTip);
  pair_property_rows(layout_, size, position);

  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Fill"), this));
  add_choice("stroke.fill", QStringLiteral("Fill Type"), core::stroke_fx_enum_labels<core::StrokeFxFill>,
      &core::StrokeFxSettings::fill, &core::StrokeFxPatch::fill, kFillTip);

  color_ = new CompactAppearanceColorControl("Color", false,
      {[this] { return begin(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}},
      this, core::StrokeFxSettings{}.color, true);
  color_->setObjectName("stroke.color");
  color_->setStableSamplingSource(true);
  color_->setToolTip(kColorTip);
  color_->configureAnimation(editor_, [this] { return addresses("stroke.color"); },
      [this] { refresh(); changed_(); }, failed_);
  color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("stroke.color")); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0);
    picker_sample_.clear();
    if (gesture_.check(result)) previewed_();
  });
  color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  updates_.push_back([this](const Entries& entries) {
    const auto first = entries.front().settings.color;
    color_->setColor(first);
    color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.color != first; }));
    color_->setVisible(any_fill(entries, core::StrokeFxFill::color));
  });
  layout_->addWidget(color_);

  auto* style = add_choice("stroke.gradient_style", QStringLiteral("Style"),
      core::stroke_fx_enum_labels<core::StrokeFxGradientStyle>, &core::StrokeFxSettings::gradient_style,
      &core::StrokeFxPatch::gradient_style, kStyleTip);
  auto* reverse = new MixedStateCheckBox(QStringLiteral("Reverse"), this, false);
  reverse->setAccessibleName("Stroke Gradient Reverse");
  reverse->setToolTip(kReverseTip);
  bind(reverse, "stroke.gradient_reverse");
  updates_.push_back([reverse](const Entries& entries) {
    const bool first = entries.front().settings.gradient_reverse;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.gradient_reverse != first; });
    const QSignalBlocker blocker(reverse);
    reverse->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto set_reverse = [this](bool value) {
    core::EffectProperties properties;
    properties.stroke.emplace().gradient_reverse = value;
    apply(properties);
  };
  bind_property_default(reverse, false, set_reverse);
  connect(reverse, &QCheckBox::clicked, this, set_reverse);
  layout_->addWidget(reverse);
  pair_property_rows(layout_, style, reverse);
  auto* angle = add_number(parameter("stroke.gradient_angle"), kAngleTip, "°");
  auto* scale = add_number(parameter("stroke.gradient_scale"), kScaleTip, " %");
  pair_property_rows(layout_, angle, scale);
  updates_.push_back([style, reverse, angle, scale](const Entries& entries) {
    const bool gradient = any_fill(entries, core::StrokeFxFill::gradient);
    for (auto* row : {style, static_cast<QWidget*>(reverse)}) row->setVisible(gradient);
    // Shape Burst runs across the band and ignores Angle and Scale.
    const bool across_artwork = std::ranges::any_of(entries, [](const auto& t) {
      return t.settings.fill == core::StrokeFxFill::gradient &&
          t.settings.gradient_style != core::StrokeFxGradientStyle::shape_burst;
    });
    for (auto* row : {angle, scale}) row->setVisible(across_artwork);
  });

  auto* pattern = make_object_reference_picker(editor_, this, "stroke.pattern", "Pattern",
      [this](std::optional<core::Uuid> value) {
        core::EffectProperties properties;
        properties.texture_source.emplace(value);
        apply(properties);
      });
  pattern->setToolTip(kPatternTip);
  bindings_.leading(editor_, pattern, {.animatable = true, .addresses = [this] { return addresses("stroke.pattern"); },
      .property = "stroke.pattern"}, [this] { refresh(); changed_(); }, failed_, this);
  layout_->addWidget(pattern);
  auto* pattern_scale = add_number(parameter("stroke.pattern_scale"), kPatternScaleTip, " %");
  auto* pattern_angle = add_number(parameter("stroke.pattern_angle"), kPatternAngleTip, "°");
  pair_property_rows(layout_, pattern_scale, pattern_angle);
  updates_.push_back([pattern, pattern_scale, pattern_angle](const Entries& entries) {
    const auto first = entries.front().pattern;
    pattern->setReference(first);
    pattern->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return t.pattern != first; }));
    const bool visible = any_fill(entries, core::StrokeFxFill::pattern);
    for (auto* row : {static_cast<QWidget*>(pattern), pattern_scale, pattern_angle}) row->setVisible(visible);
  });
  hide();
}

StrokeEffectControls::~StrokeEffectControls() {
  destroying_ = true;
  color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

QWidget* StrokeEffectControls::add_number(const core::StrokeFxParameter& spec, const char* tooltip,
                                          const char* suffix) {
  const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
  const std::string id(spec.property);
  auto* wrapper = ui::make_numeric_field(label, core::StrokeFxSettings{}.*spec.member,
      {.accessible_name = QStringLiteral("Stroke ") + label, .minimum = spec.minimum, .maximum = spec.maximum,
       .decimals = 1, .step = 1, .suffix = QString::fromUtf8(suffix)}, this);
  auto* field = wrapper->editor();
  field->setToolTip(tooltip);
  bind(field, id);
  updates_.push_back([field, member = spec.member](const Entries& entries) {
    const double first = entries.front().settings.*member;
    set_numeric_mixed(*field,
        std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, patch = spec.patch](double value) {
    if (refreshing_ || !begin()) return;
    core::EffectProperties properties;
    properties.stroke.emplace().*patch = value;
    if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(wrapper);
  return wrapper;
}

template <class Value, std::size_t Count>
QWidget* StrokeEffectControls::add_choice(const char* property, QString caption_text,
    const std::array<std::string_view, Count>& labels, Value core::StrokeFxSettings::* member,
    std::optional<Value> core::StrokeFxPatch::* patch, const char* tooltip) {
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Stroke ") + caption_text);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tooltip);
  bind(combo, property);
  updates_.push_back([combo, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo);
    combo->setProperty("vectoMixed", mixed);
    combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto set = [this, patch](Value value) {
    core::EffectProperties properties;
    properties.stroke.emplace().*patch = value;
    apply(properties);
  };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, set](int value) {
    if (!refreshing_ && value >= 0) set(static_cast<Value>(value));
  });
  bind_property_default(combo, core::StrokeFxSettings{}.*member, set);
  auto* row = new QWidget(this);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  auto* caption = new QLabel(caption_text, row);
  caption->setBuddy(combo);
  row_layout->addWidget(caption);
  row_layout->addWidget(combo, 1);
  layout_->addWidget(row);
  return row;
}

bool StrokeEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void StrokeEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::stroke;
  setVisible(active_);
  if (active_) refresh();
}

auto StrokeEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::stroke)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::stroke)
      result.push_back({t, found->stroke, found->texture_source});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> StrokeEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}

void StrokeEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}

bool StrokeEffectControls::begin() {
  if (gesture_.stale()) gesture_.release();
  return gesture_.begin_effects("Edit Stroke", [this]() -> const Entries& { return gesture_start_ = targets(); });
}

void StrokeEffectControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (begin() && gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties)))
    gesture_.commit();
}

void StrokeEffectControls::preview_color(core::Color color, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> samples;
  for (const auto& t : targets()) {
    auto value = color;
    if (rgb_only) value.alpha = t.settings.color.alpha;
    samples.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, "stroke.color"),
        value});
  }
  if (gesture_.check(editor_.colors.edit_color_values(samples, "Edit Stroke Color"))) previewed_();
}

void StrokeEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void StrokeEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}

void StrokeEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
