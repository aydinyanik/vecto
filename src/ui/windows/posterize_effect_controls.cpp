#include "posterize_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QChar>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
PosterizeEffectControls::PosterizeEffectControls(core::EditorServices& editor,SelectionProvider selected,
    std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent)
    : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("PosterizeEffectControls");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this);layout_->setContentsMargins(0,0,0,0);layout_->setSpacing(5);layout_->setAlignment(Qt::AlignTop);
  auto* channels=new QComboBox(this);
  for (const auto label:core::posterize_channels_labels) channels->addItem(QString::fromUtf8(label.data(),qsizetype(label.size())));
  channels->setAccessibleName("Posterize Channels");channels->setPlaceholderText(QString(QChar(0x2014)));
  channels->setToolTip("RGB Together uses one level count for every channel; Per Channel sets red, green and blue separately. "
      "Fields drive the level counts of the current mode.");
  bind(channels,"channels");
  updates_.push_back([channels](const Entries& entries) {
    const auto first=entries.front().settings.channels;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.channels!=first;});
    const QSignalBlocker blocker(channels);channels->setProperty("vectoMixed",mixed);channels->setCurrentIndex(mixed?-1:int(first));
  });
  connect(channels,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int value) {
    if (refreshing_ || value<0) return;P p;p.channels=static_cast<core::PosterizeChannels>(value);apply(properties(p));
  });
  bind_property_default(channels,S{}.channels,[this](core::PosterizeChannels value) {P p;p.channels=value;apply(properties(p));});
  auto* row=new QWidget(this);auto* row_layout=new QHBoxLayout(row);row_layout->setContentsMargins(0,0,0,0);row_layout->setSpacing(5);
  auto* caption=new QLabel("Channels",row);caption->setBuddy(channels);row_layout->addWidget(caption);row_layout->addWidget(channels,1);
  layout_->addWidget(row);
  const auto together=core::PosterizeChannels::together,per_channel=core::PosterizeChannels::per_channel;
  add(number("Levels","levels",&S::levels,&P::levels,"Tones per color channel, from 2 to 256, in encoded sRGB."),together);
  // The Per Channel group shows only with its rows, never as an empty subsection.
  add(new AttributeGroupTitle("Per Channel",this),per_channel);
  auto* red=number("Red Levels","red_levels",&S::red_levels,&P::red_levels,"Tones in the red channel, from 2 to 256.");
  add(red,per_channel);
  auto* green=number("Green Levels","green_levels",&S::green_levels,&P::green_levels,"Tones in the green channel, from 2 to 256.");
  add(green,per_channel);
  pair_property_rows(layout_,red,green);
  add(number("Blue Levels","blue_levels",&S::blue_levels,&P::blue_levels,"Tones in the blue channel, from 2 to 256."),per_channel);
  auto* smooth=new MixedStateCheckBox("Smooth Levels",this,S{}.smooth);smooth->setAccessibleName("Posterize Smooth Levels");
  smooth->setToolTip("Off rounds level counts to whole numbers for classic posterization. On keeps fractional counts, "
      "so animated or Field-driven levels move band edges smoothly; black and white always remain levels.");
  bind(smooth,"smooth");
  updates_.push_back([smooth](const Entries& entries) {
    const bool first=entries.front().settings.smooth;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.smooth!=first;});
    const QSignalBlocker blocker(smooth);smooth->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
  });
  connect(smooth,&QCheckBox::checkStateChanged,this,[this](Qt::CheckState value) {
    if (refreshing_ || value==Qt::PartiallyChecked) return;P p;p.smooth=value==Qt::Checked;apply(properties(p));
  });
  layout_->addWidget(smooth);hide();
}
PosterizeEffectControls::~PosterizeEffectControls() {
  destroying_=true;if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool PosterizeEffectControls::gestureActive() const {return static_cast<bool>(gesture_);}
void PosterizeEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::posterize;setVisible(active_);if (active_) refresh();
}
auto PosterizeEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t:gesture_?gesture_.effects():selected_(core::EffectType::posterize)) {
    if (std::ranges::any_of(result,[&](const auto& value) {return value.selection==t;})) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);if (!entries) continue;
    const auto found=std::ranges::find(*entries,t.effect,&core::EffectEntry::id);
    if (found!=entries->end() && found->type==core::EffectType::posterize) result.push_back({t,found->posterize});
  }return result;
}
std::vector<core::AnimationPropertyAddress> PosterizeEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
  return result;
}
void PosterizeEffectControls::bind(QWidget* field,const char* name) {
  const auto id=std::string("posterize.")+name;field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,id] {return addresses(id);},.property=id},
      [this] {refresh();changed_();},failed_,this);
}
core::EffectProperties PosterizeEffectControls::properties(const P& patch) {core::EffectProperties p;p.posterize=patch;return p;}
void PosterizeEffectControls::add(QWidget* widget,core::PosterizeChannels mode) {layout_->addWidget(widget);mode_rows_.push_back({widget,mode});}
QWidget* PosterizeEffectControls::number(const char* label,const char* name,double S::* member,
    std::optional<double> P::* edit,const char* tip) {
  auto* wrapper=ui::make_numeric_field(label,S{}.*member,{.accessible_name=QStringLiteral("Posterize ")+label,
      .minimum=core::kPosterizeMinLevels,.maximum=core::kPosterizeMaxLevels,.decimals=2,.step=1},this);
  auto* field=wrapper->editor();bind(field,name);field->setToolTip(tip);
  updates_.push_back([field,member](const Entries& entries) {
    const auto first=entries.front().settings.*member;
    set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;}),first);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit](double value) {
    if (refreshing_) return;P patch;patch.*edit=value;stream(properties(patch));
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] {gesture_.commit();});
  field->setEditingCanceledCallback([this] {gesture_.cancel();});
  return wrapper;
}
bool PosterizeEffectControls::begin() {
  return gesture_.begin_effects("Edit Posterize",[this]() -> const Entries& {return gesture_start_=targets();});
}
bool PosterizeEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),p))) return false;
  previewed_();return true;
}
void PosterizeEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;if (gesture_) gesture_.commit();if (stream(p)) gesture_.commit();
}
void PosterizeEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}
void PosterizeEffectControls::refresh_values() {
  if (gestureActive()) return;const auto entries=targets();if (entries.empty()) return;
  for (const auto& update:updates_) update(entries);
  for (const auto& [widget,mode]:mode_rows_)
    widget->setVisible(std::ranges::any_of(entries,[&](const auto& t) {return t.settings.channels==mode;}));
  bindings_.refresh();
}
void PosterizeEffectControls::refresh() {
  if (!active_ || gestureActive()) return;refreshing_=true;std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
  refreshing_=false;
}
} // namespace vecto::ui::windows
