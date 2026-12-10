#include "ink_lines_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <algorithm>
#include <map>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
QString tooltip(std::string_view property) { return attribute_tooltip(QStringLiteral("effect.item.") + text(property)); }
}
InkLinesEffectControls::InkLinesEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("InkLinesEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  std::map<std::string, QWidget*, std::less<>> rows;
  for (const auto& spec : core::kInkLinesParameters) {
    const auto label = text(spec.label);
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::InkLinesSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Ink Lines ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : spec.length ? QStringLiteral(" px") : QString{}}, this);
    auto* field = wrapper->editor();
    field->setToolTip(tooltip(id));
    bind(field, id);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !begin()) return;
      core::InkLinesPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.ink_lines = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    rows[id] = wrapper;
  }
  const auto pair = [&](const char* first, const char* second) {
    auto* a = rows.at(first); auto* b = rows.at(second);
    layout_->addWidget(a); layout_->addWidget(b); pair_property_rows(layout_, a, b);
  };
  // The shared FX heading supplies Lines; Strokes and Color follow.
  pair("ink_lines.width", "ink_lines.threshold");
  pair("ink_lines.detail_size", "ink_lines.simplify");
  pair("ink_lines.color_edges", "ink_lines.coherence");
  auto* strokes = new AttributeGroupTitle(QStringLiteral("Strokes"), this);
  strokes->setObjectName("ink_lines.strokesSection"); layout_->addWidget(strokes);
  pair("ink_lines.min_length", "ink_lines.taper");
  pair("ink_lines.weight_variation", "ink_lines.shadow_weight");
  pair("ink_lines.silhouette", "ink_lines.temporal_stability");
  auto* color = new AttributeGroupTitle(QStringLiteral("Color"), this);
  color->setObjectName("ink_lines.colorSection"); layout_->addWidget(color);
  layout_->addWidget(color_source());
  layout_->addWidget(line_color());
  darken_row_ = rows.at("ink_lines.darken"); layout_->addWidget(darken_row_);
  layout_->addWidget(lines_only());
  hide();
}
InkLinesEffectControls::~InkLinesEffectControls() {
  destroying_ = true; if (color_) color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
QWidget* InkLinesEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this); auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  field->setParent(widget);
  auto* caption = new QLabel(label, widget); caption->setBuddy(field);
  layout->addWidget(caption); layout->addWidget(field, 1);
  return widget;
}
QWidget* InkLinesEffectControls::color_source() {
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Ink Lines Color Source")); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : core::ink_lines_color_labels) combo->addItem(text(label));
  combo->setToolTip(tooltip("ink_lines.color_source")); bind(combo, "ink_lines.color_source");
  updates_.push_back([combo](const Entries& entries) {
    const auto first = entries.front().settings.color_source;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.color_source != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto submit = [this](core::InkLinesColor value) { core::InkLinesPatch patch; patch.color_source = value; apply_discrete(patch); };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<core::InkLinesColor>(value));
  });
  bind_property_default(combo, core::InkLinesSettings{}.color_source, submit);
  return row(QStringLiteral("Color Source"), combo);
}
QWidget* InkLinesEffectControls::lines_only() {
  auto* field = new MixedStateCheckBox("Lines Only", this, false);
  field->setAccessibleName("Ink Lines Lines Only"); field->setToolTip(tooltip("ink_lines.lines_only"));
  bind(field, "ink_lines.lines_only");
  updates_.push_back([field](const Entries& entries) {
    const bool first = entries.front().settings.lines_only;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.lines_only != first; });
    const QSignalBlocker blocker(field); field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto set = [this](bool value) { core::InkLinesPatch patch; patch.lines_only = value; apply_discrete(patch); };
  connect(field, &QCheckBox::checkStateChanged, this, [this,set](Qt::CheckState state) {
    if (!refreshing_ && state != Qt::PartiallyChecked) set(state == Qt::Checked);
  });
  bind_property_default(field, false, set);
  return field;
}
QWidget* InkLinesEffectControls::line_color() {
  color_ = new CompactAppearanceColorControl("Line Color", false,
      {[this] { return begin(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this, core::InkLinesSettings{}.color, true);
  color_->setObjectName("ink_lines.color"); color_->setStableSamplingSource(true);
  color_->setToolTip(tooltip("ink_lines.color"));
  color_->configureAnimation(editor_, [this] { return addresses("ink_lines.color"); }, [this] { refresh(); changed_(); }, failed_);
  color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("ink_lines.color")); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0); picker_sample_.clear();
    if (!gesture_.check(result)) return; refresh_values(); previewed_();
  });
  color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  return color_;
}
void InkLinesEffectControls::preview_color(core::Color value, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = t.settings.color.alpha;
    values.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, "ink_lines.color"), value});
  }
  if (!gesture_.check(editor_.colors.edit_color_values(values, "Edit Ink Lines Color"))) return;
  refresh_values(); previewed_();
}
bool InkLinesEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void InkLinesEffectControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture(); if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::ink_lines;
  setVisible(active_); if (active_) refresh();
}
auto InkLinesEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::ink_lines)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::ink_lines) result.push_back({t, found->ink_lines});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> InkLinesEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void InkLinesEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void InkLinesEffectControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release(); gesture_start_.clear(); picker_sample_.clear(); if (color_) color_->cancelEditing();
}
bool InkLinesEffectControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Ink Lines", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
void InkLinesEffectControls::apply_discrete(const core::InkLinesPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!begin()) return;
  core::EffectProperties properties; properties.ink_lines = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void InkLinesEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void InkLinesEffectControls::refresh_values() {
  const auto entries = targets(); if (entries.empty()) return;
  const bool previous = refreshing_; refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  const auto first = entries.front().settings.color; color_->setColor(first);
  color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.color != first; }));
  // Darken only applies when the line color is sampled from the image.
  darken_row_->setVisible(std::ranges::all_of(entries, [](const auto& t) {
    return t.settings.color_source == core::InkLinesColor::darkened_source; }));
  bindings_.refresh(); refreshing_ = previous;
}
void InkLinesEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { if (!gestureActive()) refresh_values(); });
}
} // namespace vecto::ui::windows
