#include "color_adjustment_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>

namespace vecto::ui::windows {
namespace {
core::EffectProperties replace_patch(core::ColorReplacePatch patch) {core::EffectProperties p;p.color_replace=patch;return p;}
core::EffectProperties balance_patch(core::TemperatureTintPatch patch) {core::EffectProperties p;p.temperature_tint=patch;return p;}
}
ColorAdjustmentControls::ColorAdjustmentControls(core::EffectType type,core::EditorServices& editor,SelectionProvider selected,
    std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent)
    : QWidget(parent),type_(type),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  const bool replace=type==core::EffectType::color_replace;
  const bool overlay=type==core::EffectType::color_overlay;
  setObjectName(overlay?"ColorOverlayEffectControls":replace?"ColorReplaceEffectControls":"TemperatureTintEffectControls");
  setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this);layout_->setContentsMargins(0,0,0,0);layout_->setSpacing(5);layout_->setAlignment(Qt::AlignTop);
  if (replace) {
    color(true);color(false);
    layout_->addWidget(new AttributeGroupTitle("Match",this));
    const core::ColorReplaceSettings defaults;
    number("Tolerance","color_replace.tolerance",0,1,defaults.tolerance,[](const Target& t) {return t.replace.tolerance;},
        [](double v) {return replace_patch({.tolerance=v});},
        "Perceptual color distance from Source Color. Higher values select a wider range; 0 matches only the source.");
    number("Softness","color_replace.softness",0,1,defaults.softness,[](const Target& t) {return t.replace.softness;},
        [](double v) {return replace_patch({.softness=v});},
        "Feather width beyond Tolerance, in the same perceptual distance units. 0 gives a hard selection edge.");
    pair_property_rows(layout_,layout_->itemAt(3)->widget(),layout_->itemAt(4)->widget());
    auto* shading=new MixedStateCheckBox("Preserve Shading",this,defaults.preserve_shading);
    shading->setAccessibleName("Color Replace Preserve Shading");
    shading->setToolTip("Keep color and lightness variation relative to Source Color. Off replaces selected pixels with a flat Target Color.");
    bind(shading,"color_replace.preserve_shading");
    updates_.push_back([shading](const Entries& entries) {
      const bool first=entries.front().replace.preserve_shading;
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.replace.preserve_shading!=first;});
      const QSignalBlocker blocker(shading);shading->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
    });
    connect(shading,&QCheckBox::checkStateChanged,this,[this](Qt::CheckState value) {
      if (!refreshing_ && value!=Qt::PartiallyChecked) apply(replace_patch({.preserve_shading=value==Qt::Checked}));
    });
    layout_->addWidget(shading);
  } else if (type==core::EffectType::shadows_highlights) {
    setObjectName("ShadowsHighlightsEffectControls");
    const core::ShadowsHighlightsSettings defaults;
    constexpr std::array labels{"Amount","Tonal Width","Radius","Amount","Tonal Width","Radius",
        "Color","Contrast","Black Clip","White Clip"};
    std::array<QWidget*,10> rows{};
    for (std::size_t i=0;i<core::shadows_highlights_fields.size();++i) {
      const auto& f=core::shadows_highlights_fields[i];
      if (i==0) layout_->addWidget(new AttributeGroupTitle("Shadows",this));
      if (i==3) layout_->addWidget(new AttributeGroupTitle("Highlights",this));
      if (i==6) layout_->addWidget(new AttributeGroupTitle("Adjustments",this));
      number(labels[i],f.property,f.minimum,f.maximum,defaults.*f.member,
          [member=f.member](const Target& t) {return t.recovery.*member;},
          [member=f.patch](double v) {core::EffectProperties p;core::ShadowsHighlightsPatch patch;patch.*member=v;p.shadows_highlights=patch;return p;},
          f.help,f.display_scale);
      rows[i]=layout_->itemAt(layout_->count()-1)->widget();
      rows[i]->findChild<QDoubleSpinBox*>()->setAccessibleName(QStringLiteral("Shadows / Highlights ")+f.label);
    }
    pair_property_rows(layout_,rows[1],rows[2]);
    pair_property_rows(layout_,rows[4],rows[5]);
    pair_property_rows(layout_,rows[6],rows[7]);
    pair_property_rows(layout_,rows[8],rows[9]);
  } else if (overlay) {
    color(false);
  } else {
    number("Temperature","temperature_tint.temperature",-1,1,0,[](const Target& t) {return t.balance.temperature;},
        [](double v) {return balance_patch({.temperature=v});},
        "Relative white balance: negative cools toward blue, positive warms toward amber. 0 is neutral; this is not a Kelvin value.");
    number("Tint","temperature_tint.tint",-1,1,0,[](const Target& t) {return t.balance.tint;},
        [](double v) {return balance_patch({.tint=v});},
        "Negative shifts toward green, positive toward magenta. 0 is neutral. Input transparency and extended highlights are retained.");
    pair_property_rows(layout_,layout_->itemAt(0)->widget(),layout_->itemAt(1)->widget());
  }
  hide();
}
ColorAdjustmentControls::~ColorAdjustmentControls() {
  destroying_=true;
  if (source_) source_->cancelEditing();if (target_) target_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool ColorAdjustmentControls::gestureActive() const {return static_cast<bool>(gesture_);}
void ColorAdjustmentControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture();
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==type_;setVisible(active_);if (active_) refresh();
}
auto ColorAdjustmentControls::targets() const -> Entries {
  Entries result;
  for (const auto& selection:gesture_?gesture_.effects():selected_(type_)) {
    if (std::ranges::any_of(result,[&](const auto& t) {return t.selection==selection;})) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);if (!entries) continue;
    const auto found=std::ranges::find(*entries,selection.effect,&core::EffectEntry::id);
    if (found!=entries->end() && found->type==type_) result.push_back({selection,found->color_replace,found->temperature_tint,found->overlay_color,found->shadows_highlights});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> ColorAdjustmentControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_) for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
  return result;
}
void ColorAdjustmentControls::bind(QWidget* field,const char* property) {
  const std::string id(property);field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,id] {return addresses(id);},.property=id},
      [this] {refresh();changed_();},failed_,this);
}
void ColorAdjustmentControls::number(const char* label,const char* property,double minimum,double maximum,double initial,
    std::function<double(const Target&)> read,std::function<core::EffectProperties(double)> edit,const char* tip, double display_scale) {
  const auto title=core::effect_type_display_name(type_);
  auto* wrapper=ui::make_numeric_field(label,initial*display_scale,{.accessible_name=QString::fromUtf8(title.data(),qsizetype(title.size()))+" "+label,
      .minimum=minimum*display_scale,.maximum=maximum*display_scale,.decimals=type_==core::EffectType::shadows_highlights?3:1,.step=1},this);
  auto* field=wrapper->editor();bind(field,property);field->setToolTip(tip);
  updates_.push_back([field,read=std::move(read),display_scale](const Entries& entries) {
    const auto first=read(entries.front());
    set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return read(t)!=first;}),first*display_scale);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit=std::move(edit),display_scale](double value) {
    if (!refreshing_) stream(edit(value/display_scale));
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] {gesture_.commit();});
  field->setEditingCanceledCallback([this] {gesture_.cancel();});layout_->addWidget(wrapper);
}
const char* ColorAdjustmentControls::color_property(bool source) const {
  return type_==core::EffectType::color_overlay?"overlay_color":source?"color_replace.source_color":"color_replace.target_color";
}
core::Color ColorAdjustmentControls::color_value(const Target& target,bool source) const {
  return type_==core::EffectType::color_overlay?target.overlay:source?target.replace.source_color:target.replace.target_color;
}
void ColorAdjustmentControls::color(bool source) {
  const char* property=color_property(source);
  const bool overlay=type_==core::EffectType::color_overlay;
  const core::ColorReplaceSettings defaults;
  auto* control=new CompactAppearanceColorControl(overlay?"Color":source?"Source Color":"Target Color",false,
      {[this] {return begin();},[this,source](core::Color value) {preview_color(value,source);},
       [this] {gesture_.commit();},[this] {gesture_.cancel();},{},{}},this,
       overlay?core::EffectEntry{}.overlay_color:source?defaults.source_color:defaults.target_color,true);
  (source?source_:target_)=control;control->setObjectName(property);control->setStableSamplingSource(true);
  if (source) control->setEffectInputSampling([this] {
    std::vector<core::EffectSelection> effects;for (const auto& target:targets()) effects.push_back(target.selection);return effects;
  });
  control->setToolTip(overlay?"Replace all input RGB with this color, keeping input alpha. Click for the picker or drag to sample. Swatch alpha is ignored; use FX Opacity for strength.":
      source?"Color to select. Click for the picker, or drag to sample the artwork before replacement. Swatch alpha is ignored.":
      "Replacement color. Click for the picker, or drag to sample the artwork before replacement. Input alpha is preserved; use FX Opacity for strength.");
  control->configureAnimation(editor_,[this,property] {return addresses(property);},[this] {refresh();changed_();},failed_);
  control->setPickerSamplingCallbacks([this,property] {picker_sample_.begin(editor_,addresses(property));},[this] {
    const auto result=picker_sample_.preview(editor_,0.0);picker_sample_.clear();
    if (!gesture_.check(result)) return;
    refresh_colors();previewed_();
  });
  control->setSamplePreview([this,source](core::Color value) {preview_color(value,source,true);});layout_->addWidget(control);
}
void ColorAdjustmentControls::preview_color(core::Color value,bool source,bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t:targets()) {
    if (rgb_only) value.alpha=color_value(t,source).alpha;
    values.push_back({{},t.selection.definition,core::effect_animation_property(t.selection.effect,color_property(source)),value});
  }
  if (!gesture_.check(editor_.colors.edit_color_values(values,"Edit Color Adjustment Color"))) return;
  refresh_colors();previewed_();
}
void ColorAdjustmentControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release();gesture_start_.clear();
  if (source_) source_->cancelEditing();if (target_) target_->cancelEditing();
}
bool ColorAdjustmentControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Color Adjustment",[this]() -> const Entries& {return gesture_start_=targets();});
}
bool ColorAdjustmentControls::stream(const core::EffectProperties& properties) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),properties))) return false;
  previewed_();return true;
}
void ColorAdjustmentControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;if (gesture_) gesture_.commit();if (stream(properties)) gesture_.commit();
}
void ColorAdjustmentControls::finish(const core::ActionResult& result) {
  if (destroying_) return;refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}
void ColorAdjustmentControls::refresh_colors() {
  if (!source_ && !target_) return;const auto entries=targets();if (entries.empty()) return;
  for (const bool source:{true,false}) if (auto* control=source?source_:target_) {
    const auto first=color_value(entries.front(),source);control->setColor(first);
    control->setMixedColor(std::ranges::any_of(entries,[&](const auto& t) {return color_value(t,source)!=first;}));
  }
}
void ColorAdjustmentControls::refresh_values() {
  if (gestureActive()) return;const auto entries=targets();if (entries.empty()) return;
  for (const auto& update:updates_) update(entries);refresh_colors();bindings_.refresh();
}
void ColorAdjustmentControls::refresh() {
  if (!active_ || gestureActive()) return;refreshing_=true;std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
  refreshing_=false;
}
} // namespace vecto::ui::windows
