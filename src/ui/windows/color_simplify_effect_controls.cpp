#include "color_simplify_effect_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <map>

namespace vecto::ui::windows {
ColorSimplifyEffectControls::ColorSimplifyEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("ColorSimplifyEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  const auto combo = [this,layout]<class T, std::size_t N>(const char* label, const char* property,
      const std::array<std::string_view, N>& labels, T core::ColorSimplifySettings::* member,
      std::optional<T> core::ColorSimplifyPatch::* patch) {
    auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
    auto* field = new QComboBox(row); field->setObjectName(property);
    field->setAccessibleName(QStringLiteral("Color Simplify ") + label);
    field->setPlaceholderText(QString(QChar(0x2014)));
    for (const auto text : labels) field->addItem(QString::fromUtf8(text.data(), qsizetype(text.size())));
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
        .property = property}, [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([field,row,member,property](const Entries& entries) {
      row->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
        return core::color_simplify_parameter_applies(t.settings, property);
      }));
      const auto first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
      const QSignalBlocker blocker(field); field->setProperty("vectoMixed", mixed);
      field->setCurrentIndex(mixed ? -1 : int(first));
    });
    const auto edit = [this,patch](T value) { core::ColorSimplifyPatch p; p.*patch = value; apply(p, true); };
    connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [edit](int value) { if (value >= 0) edit(static_cast<T>(value)); });
    bind_property_default(field, core::ColorSimplifySettings{}.*member, edit);
    auto* caption = new QLabel(label, row); caption->setBuddy(field);
    row_layout->addWidget(caption); row_layout->addWidget(field, 1); layout->addWidget(row);
  };
  combo("Mode", "color_simplify.mode", core::color_simplify_mode_labels,
      &core::ColorSimplifySettings::mode, &core::ColorSimplifyPatch::mode);
  std::map<std::string, QWidget*, std::less<>> rows;
  for (const auto spec : core::kColorSimplifyParameters) {
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::ColorSimplifySettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Color Simplify ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = spec.scrub_step, .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor(); field->setObjectName(QString::fromStdString(id));
    field->setToolTip(QString::fromUtf8(spec.tooltip.data(), qsizetype(spec.tooltip.size())));
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,id] { return addresses(id); }, .property = id},
        [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      wrapper->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
        return core::color_simplify_parameter_applies(t.settings, spec.property);
      }));
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      core::ColorSimplifyPatch patch; patch.*spec.patch = value / spec.display_scale; apply(patch, false);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); }); rows[id] = wrapper;
  }
  // Simplification (the shared FX page title), then Regions / Output and folded tuning.
  for (const auto* id : {"color_simplify.radius", "color_simplify.color_tolerance", "color_simplify.lightness",
      "color_simplify.chroma", "color_simplify.edge_protection"}) layout->addWidget(rows.at(id));
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Regions / Output"), this));
  combo("Output", "color_simplify.output", core::color_simplify_output_labels,
      &core::ColorSimplifySettings::output, &core::ColorSimplifyPatch::output);
  for (const auto* id : {"color_simplify.merge_tolerance", "color_simplify.minimum_region_size",
      "color_simplify.outline_width"}) layout->addWidget(rows.at(id));
  color_ = new CompactAppearanceColorControl("Outline Color", false,
      {[this] { return begin(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this,
      core::ColorSimplifySettings{}.outline_color, true);
  color_->setObjectName("color_simplify.outline_color"); color_->setStableSamplingSource(true);
  color_->setEffectInputSampling([this] {
    std::vector<core::EffectSelection> result;
    for (const auto& t : targets()) result.push_back(t.selection);
    return result;
  });
  color_->configureAnimation(editor_, [this] { return addresses("color_simplify.outline_color"); },
      [this] { refresh(); changed_(); }, failed_);
  color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("color_simplify.outline_color")); },
      [this] {
        const auto result = picker_sample_.preview(editor_, 0.0); picker_sample_.clear();
        if (gesture_.check(result)) { refresh_color(); previewed_(); }
      });
  color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  layout->addWidget(color_);
  auto* advanced = new CollapsibleAttributeSection(QStringLiteral("Advanced"), [&](QWidget* parent) {
    auto* body = new QWidget(parent); auto* column = new QVBoxLayout(body);
    column->setContentsMargins(0, 0, 0, 0); column->setSpacing(5);
    column->addWidget(rows.at("color_simplify.temporal_stability")); return body;
  }, this);
  advanced->setDefaultExpanded(false); layout->addWidget(advanced); hide();
}
ColorSimplifyEffectControls::~ColorSimplifyEffectControls() {
  destroying_ = true; color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool ColorSimplifyEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void ColorSimplifyEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) { gesture_.release(); color_->cancelEditing(); }
  if (gestureActive()) return;
  active_ = effect && effect->type == core::EffectType::color_simplify;
  setVisible(active_); if (active_) refresh();
}
auto ColorSimplifyEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::color_simplify)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::color_simplify) result.push_back({t, found->color_simplify});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> ColorSimplifyEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
bool ColorSimplifyEffectControls::begin() {
  if (gesture_.stale()) gesture_.release();
  return gesture_.begin_effects("Edit Color Simplify", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
void ColorSimplifyEffectControls::apply(core::ColorSimplifyPatch patch, bool commit) {
  if (refreshing_) return;
  if (commit && gesture_) gesture_.commit();
  if (!begin()) return;
  core::EffectProperties properties; properties.color_simplify = patch;
  if (!gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) return;
  if (commit) gesture_.commit(); else previewed_();
}
void ColorSimplifyEffectControls::preview_color(core::Color value, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = t.settings.outline_color.alpha;
    values.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect,
        "color_simplify.outline_color"), value});
  }
  if (gesture_.check(editor_.colors.edit_color_values(values, "Edit Color Simplify Outline"))) {
    refresh_color(); previewed_();
  }
}
void ColorSimplifyEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void ColorSimplifyEffectControls::refresh_color() {
  const auto entries = targets(); if (entries.empty()) return;
  color_->setVisible(std::ranges::all_of(entries, [](const auto& t) {
    return core::color_simplify_parameter_applies(t.settings, "color_simplify.outline_color");
  }));
  const auto first = entries.front().settings.outline_color; color_->setColor(first);
  color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.outline_color != first; }));
}
void ColorSimplifyEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  refresh_color(); bindings_.refresh();
}
void ColorSimplifyEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
