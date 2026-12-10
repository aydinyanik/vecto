#include "crosshatch_effect_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "attribute_tooltips.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <algorithm>
#include <array>
#include <map>

namespace vecto::ui::windows {
template <class T, std::size_t N>
void CrosshatchEffectControls::add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
    T core::CrosshatchSettings::* member, std::optional<T> core::CrosshatchPatch::* edit, const char* tip) {
  const std::string id = std::string("crosshatch.") + name;
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Crosshatch ") + caption); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tip); bind(combo, id);
  updates_.push_back([combo,member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto submit = [this,edit](T value) { core::CrosshatchPatch patch; patch.*edit = value; apply_discrete(patch); };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<T>(value));
  });
  bind_property_default(combo, core::CrosshatchSettings{}.*member, submit);
  auto* row = new QWidget(this); row->setObjectName(QString::fromStdString(id+".row"));
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  combo->setParent(row);
  auto* label = new QLabel(caption, row); label->setBuddy(combo);
  row_layout->addWidget(label); row_layout->addWidget(combo, 1); layout_->addWidget(row);
  // Each choice row may carry one paired toggle beside the dropdown.
  struct Toggle {
    const char* choice;
    const char* caption;
    const char* accessible;
    const char* property;
    bool core::CrosshatchSettings::* flag;
    std::optional<bool> core::CrosshatchPatch::* patch_flag;
  };
  static constexpr std::array toggles{
      Toggle{"crosshatch.tone_source", "Invert", "Crosshatch Invert Tone", "crosshatch.tone_invert",
             &core::CrosshatchSettings::tone_invert, &core::CrosshatchPatch::tone_invert},
      Toggle{"crosshatch.direction_source", "Invert", "Crosshatch Invert Direction", "crosshatch.direction_invert",
             &core::CrosshatchSettings::direction_invert, &core::CrosshatchPatch::direction_invert},
      Toggle{"crosshatch.mode", "Strokes Only", "Crosshatch Strokes Only", "crosshatch.strokes_only",
             &core::CrosshatchSettings::strokes_only, &core::CrosshatchPatch::strokes_only}};
  const auto toggle=std::ranges::find_if(toggles,[&](const Toggle& t) { return id==t.choice; });
  if (toggle!=toggles.end()) {
    const auto flag=toggle->flag;
    const auto patch_flag=toggle->patch_flag;
    const std::string property=toggle->property;
    auto* check=new MixedStateCheckBox(toggle->caption,row,false);
    check->setAccessibleName(toggle->accessible);
    check->setToolTip(attribute_tooltip(QString::fromStdString("effect.item."+property)));
    bind(check,property); row_layout->addWidget(check);
    updates_.push_back([check,flag](const Entries& entries) {
      const bool first=entries.front().settings.*flag;
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*flag!=first;});
      const QSignalBlocker blocker(check);
      check->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
    });
    const auto set=[this,patch_flag](bool value) {
      core::CrosshatchPatch patch; patch.*patch_flag=value; apply_discrete(patch);
    };
    connect(check,&QCheckBox::checkStateChanged,this,[this,set](Qt::CheckState state) {
      if (!refreshing_ && state!=Qt::PartiallyChecked) set(state==Qt::Checked);
    });
    bind_property_default(check,false,set);
  }
}
CrosshatchEffectControls::CrosshatchEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("CrosshatchEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  add_choice("Mode", "mode", core::crosshatch_labels<core::CrosshatchMode>, &core::CrosshatchSettings::mode, &core::CrosshatchPatch::mode,
      attribute_tooltip("effect.item.crosshatch.mode").toUtf8().constData());
  add_choice("Brush Texture", "texture", core::crosshatch_labels<core::CrosshatchBrushTexture>, &core::CrosshatchSettings::texture, &core::CrosshatchPatch::texture,
      attribute_tooltip("effect.item.crosshatch.texture").toUtf8().constData());
  add_choice("Ink Color", "ink_color", core::crosshatch_labels<core::CrosshatchInk>, &core::CrosshatchSettings::ink_color, &core::CrosshatchPatch::ink_color,
      attribute_tooltip("effect.item.crosshatch.ink_color").toUtf8().constData());
  add_choice("Tone Source", "tone_source", core::crosshatch_labels<core::CrosshatchTone>, &core::CrosshatchSettings::tone_source, &core::CrosshatchPatch::tone_source,
      attribute_tooltip("effect.item.crosshatch.tone_source").toUtf8().constData());
  add_choice("Direction Source", "direction_source", core::crosshatch_labels<core::CrosshatchDirection>, &core::CrosshatchSettings::direction_source, &core::CrosshatchPatch::direction_source,
      attribute_tooltip("effect.item.crosshatch.direction_source").toUtf8().constData());
  add_choice("Motion Anchoring", "anchoring", core::crosshatch_labels<core::CrosshatchAnchoring>, &core::CrosshatchSettings::anchoring, &core::CrosshatchPatch::anchoring,
      attribute_tooltip("effect.item.crosshatch.anchoring").toUtf8().constData());
  std::map<std::string,QWidget*> rows;
  for (std::size_t i = 0; i < core::kCrosshatchParameters.size(); ++i) {
    const auto spec = core::kCrosshatchParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::CrosshatchSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Crosshatch ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor();
    field->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromStdString(id)));
    bind(field, id);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Crosshatch",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::CrosshatchPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.crosshatch = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout_->addWidget(wrapper); rows.emplace(id,wrapper);
  }
  // The shared FX heading supplies Strokes. Keep the same widgets/bindings
  // while arranging paired numeric rows and the standard inspector dividers.
  while (auto* item=layout_->takeAt(0)) delete item;
  const auto pair=[&](const char* first,const char* second) {
    auto* a=rows.at(first);auto* b=rows.at(second);
    layout_->addWidget(a);layout_->addWidget(b);pair_property_rows(layout_,a,b);
  };
  const auto choice=[&](const char* property) {
    layout_->addWidget(findChild<QWidget*>(QString::fromLatin1(property)+".row"));
  };
  const auto row=[&](const char* property) {
    return findChild<QWidget*>(QString::fromLatin1(property)+".row");
  };
  choice("crosshatch.mode");
  pair("crosshatch.length","crosshatch.overlap");
  pair("crosshatch.width","crosshatch.spacing");
  pair("crosshatch.brush_width","crosshatch.detail");
  pair("crosshatch.clustering","crosshatch.irregularity");
  choice("crosshatch.texture");
  layout_->addWidget(rows.at("crosshatch.texture_strength"));
  auto* ink=new AttributeGroupTitle("Ink & Shading",this);
  ink->setObjectName("crosshatch.inkSection");layout_->addWidget(ink);
  choice("crosshatch.tone_source");choice("crosshatch.ink_color");
  hatch_widgets_={rows.at("crosshatch.width"),rows.at("crosshatch.spacing"),rows.at("crosshatch.clustering"),
      ink,row("crosshatch.tone_source"),row("crosshatch.ink_color")};
  paint_widgets_={rows.at("crosshatch.brush_width"),rows.at("crosshatch.detail"),row("crosshatch.texture"),
      rows.at("crosshatch.texture_strength")};
  add_ink_color();
  layout_->addWidget(rows.at("crosshatch.color_averaging"));
  auto* flow=new AttributeGroupTitle("Flow & Motion",this);
  flow->setObjectName("crosshatch.flowSection");layout_->addWidget(flow);
  choice("crosshatch.direction_source");
  pair("crosshatch.angle","crosshatch.scale");
  layout_->addWidget(rows.at("crosshatch.following"));
  choice("crosshatch.anchoring");
  hide();
}
void CrosshatchEffectControls::add_ink_color() {
  ink_custom_ = new CompactAppearanceColorControl("Custom Ink", false,
      {[this] { return begin_color(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this,
      core::CrosshatchSettings{}.ink_custom, true);
  ink_custom_->setObjectName("crosshatch.ink_custom");
  ink_custom_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.crosshatch.ink_custom")));
  ink_custom_->setStableSamplingSource(true);
  ink_custom_->setEffectInputSampling([this] {
    std::vector<core::EffectSelection> result;
    for (const auto& t : targets()) result.push_back(t.selection);
    return result;
  });
  ink_custom_->configureAnimation(editor_, [this] { return addresses("crosshatch.ink_custom"); },
      [this] { refresh(); changed_(); }, failed_);
  ink_custom_->setPickerSamplingCallbacks(
      [this] { picker_sample_.begin(editor_, addresses("crosshatch.ink_custom")); },
      [this] {
        const auto result = picker_sample_.preview(editor_, 0.0);
        picker_sample_.clear();
        if (gesture_.check(result)) {
          refresh_color();
          previewed_();
        }
      });
  ink_custom_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  layout_->addWidget(ink_custom_);
}
bool CrosshatchEffectControls::begin_color() {
  if (gesture_.stale()) gesture_.release();
  return gesture_.begin_effects("Edit Crosshatch",
      [this]() -> const Entries& { return gesture_start_ = targets(); });
}
void CrosshatchEffectControls::preview_color(core::Color value, bool rgb_only) {
  if (!begin_color()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = t.settings.ink_custom.alpha;
    values.push_back({{}, t.selection.definition,
        core::effect_animation_property(t.selection.effect, "crosshatch.ink_custom"), value});
  }
  if (gesture_.check(editor_.colors.edit_color_values(values, "Edit Crosshatch Ink"))) {
    refresh_color();
    previewed_();
  }
}
void CrosshatchEffectControls::refresh_color() {
  const auto entries = targets();
  if (entries.empty()) return;
  // The well applies to Custom ink only, so it shows when every target uses it.
  ink_custom_->setVisible(std::ranges::all_of(entries, [](const auto& t) {
    return t.settings.mode == core::CrosshatchMode::hatch && t.settings.ink_color == core::CrosshatchInk::custom;
  }));
  const auto first = entries.front().settings.ink_custom;
  ink_custom_->setColor(first);
  ink_custom_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) {
    return t.settings.ink_custom != first;
  }));
}
CrosshatchEffectControls::~CrosshatchEffectControls() {
  destroying_ = true;
  ink_custom_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool CrosshatchEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void CrosshatchEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) {
    gesture_.release();
    ink_custom_->cancelEditing();
  }
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::crosshatch;
  setVisible(active_); if (active_) refresh();
}
auto CrosshatchEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::crosshatch)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::crosshatch) result.push_back({t, found->crosshatch});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> CrosshatchEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void CrosshatchEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void CrosshatchEffectControls::apply_discrete(const core::CrosshatchPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Crosshatch", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.crosshatch = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void CrosshatchEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void CrosshatchEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  const auto uses=[&](core::CrosshatchMode mode) {
    return std::ranges::any_of(entries,[&](const auto& t) { return t.settings.mode==mode; });
  };
  const bool hatch=uses(core::CrosshatchMode::hatch);
  const bool paint=uses(core::CrosshatchMode::paint);
  for (auto* widget : hatch_widgets_) widget->setVisible(hatch);
  for (auto* widget : paint_widgets_) widget->setVisible(paint);
  refresh_color();
  bindings_.refresh();
}
void CrosshatchEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
