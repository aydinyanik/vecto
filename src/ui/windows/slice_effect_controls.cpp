#include "slice_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "object_reference_picker.hpp"

namespace vecto::ui::windows {

SliceEffectControls::SliceEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("SliceEffectControls"); setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this); layout_->setContentsMargins(0,0,0,0);
  layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop); setup(); hide();
}

SliceEffectControls::~SliceEffectControls() {if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();}

bool SliceEffectControls::gestureActive() const {return static_cast<bool>(gesture_);}

void SliceEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::slice;
  setVisible(active_); if (active_) refresh();
}

auto SliceEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& target:gesture_?gesture_.effects():selected_(core::EffectType::slice)) {
    const auto* effects=editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect); if (!effects) continue;
    const auto found=std::ranges::find(*effects,target.effect,&core::EffectEntry::id);
    if (found!=effects->end() && found->type==core::EffectType::slice) result.push_back({target,*found});
  }
  return result;
}

void SliceEffectControls::bind(QWidget* field,const std::string& name) {
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,name] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
    return result;
  }},[this] {refresh();changed_();},failed_,this);
}

core::EffectProperties SliceEffectControls::properties(const P& patch) {core::EffectProperties p;p.slice=patch;return p;}

QWidget* SliceEffectControls::add(QWidget* widget,Predicate predicate) {
  layout_->addWidget(widget); if (predicate) visibility_.push_back({widget,std::move(predicate)}); return widget;
}

QWidget* SliceEffectControls::row(const char* label,QWidget* field) {
  auto* result=new QWidget(this); auto* layout=new QHBoxLayout(result);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  auto* caption=new QLabel(label,result); caption->setBuddy(field);
  layout->addWidget(caption);layout->addWidget(field,1);return result;
}

QWidget* SliceEffectControls::pair(QWidget* x,QWidget* y,bool constrained) {
  auto* result=new QWidget(this);auto* layout=new QHBoxLayout(result);
  layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);layout->addWidget(x,1);layout->addWidget(y,1);
  if (constrained) visibility_.push_back({y,[](const S& s) {return !s.uniform_scale;}});
  return result;
}

void SliceEffectControls::setup() {
  const auto grid=[](const S& s) {return s.mode==Mode::grid;};
  const auto voronoi=[](const S& s) {return s.mode==Mode::voronoi;};
  const auto custom=[](const S& s) {return s.mode==Mode::custom;};
  auto* strength=add(number("Strength","strength",&S::strength,&P::strength,0,1,1,100));
  strength->setToolTip("Scale Slice transforms, color changes, Shuffle and grid size variation together. Zero restores the input.");
  add(combo("Source","mode",&S::mode,&P::mode,{"Grid","Voronoi","Custom Curves"}));
  add(pair(number("Columns","columns",&S::columns,&P::columns,1,64),
           number("Rows","rows",&S::rows,&P::rows,1,64)),grid);
  auto* sizes=add(pair(number("Width random","column_variation",&S::column_variation,&P::column_variation,0,1,1,100),
           number("Height random","row_variation",&S::row_variation,&P::row_variation,0,1,1,100)),grid);
  sizes->setToolTip("Vary column widths and row heights without opening gaps. Fields can drive Column Width and Row Height.");
  add(check("Shuffle tiles","shuffle",&S::shuffle,&P::shuffle),grid);
  add(number("Count","count",&S::count,&P::count,1,512),voronoi);
  add(number("Layout seed","layout_seed",&S::layout_seed,&P::layout_seed,0,2147483647),[](const S& s) {return s.mode!=Mode::custom;});
  add(reference(),custom);
  auto* hide_open=add(check("Hide open areas","hide_open_areas",&S::hide_open_areas,&P::hide_open_areas),custom);
  hide_open->setToolTip("Make gaps and holes outside the slice regions transparent. Turn off to retain the original input there.");
  auto* edge=add(combo("Edge handling","edge",&S::edge,&P::edge,{"Mirror","Repeat","Clamp","Transparent","Free Pieces (Unclipped)"}));
  edge->setToolTip("Free Pieces moves the cut-out boundaries with their contents and allows them outside the original image frame.");
  auto* seed=add(number("Random seed","seed",&S::seed,&P::seed,0,2147483647));
  seed->setToolTip("Stable per-slice variations and Grid Shuffle; independent of the layout seed.");
  auto* transform_label=new AttributeGroupTitle("Content Transform",this);add(transform_label);
  updates_.push_back([transform_label](const Entries& entries) {
    const QString title=std::ranges::all_of(entries,[](const auto& t) {return t.entry.slice.edge==core::SliceEdge::free_pieces;})
        ?"Piece Transform":"Content Transform";
    transform_label->setText(title.toUpper());transform_label->setAccessibleName(title);
  });
  add(pair(number("Position X","position_x",&S::position_x,&P::position_x,-1e6,1e6),
           number("Position Y","position_y",&S::position_y,&P::position_y,-1e6,1e6)));
  add(pair(number("Position rnd X","random_position_x",&S::random_position_x,&P::random_position_x,0,1e6),
           number("Position rnd Y","random_position_y",&S::random_position_y,&P::random_position_y,0,1e6)));
  auto* uniform=add(check("Uniform scale","uniform_scale",&S::uniform_scale,&P::uniform_scale));
  uniform->setToolTip("Use Scale X and Random Scale X for both axes. Separate Y values are retained.");
  add(pair(number("Scale X","scale_x",&S::scale_x,&P::scale_x,.001,100,1,100),
           number("Scale Y","scale_y",&S::scale_y,&P::scale_y,.001,100,1,100),true));
  add(pair(number("Scale rnd X","random_scale_x",&S::random_scale_x,&P::random_scale_x,0,1,1,100),
           number("Scale rnd Y","random_scale_y",&S::random_scale_y,&P::random_scale_y,0,1,1,100),true));
  add(pair(number("Rotation","rotation",&S::rotation,&P::rotation,-3600,3600),
           number("Random","random_rotation",&S::random_rotation,&P::random_rotation,0,3600)));
  add(new AttributeGroupTitle("Slice Color",this));
  add(pair(number("Opacity","opacity",&S::opacity,&P::opacity,0,1,1,100),
           number("Random","random_opacity",&S::random_opacity,&P::random_opacity,0,1,1,100)));
  add(pair(number("Hue","hue",&S::hue,&P::hue,-180,180),
           number("Random","random_hue",&S::random_hue,&P::random_hue,0,180)));
  add(pair(number("Saturation","saturation",&S::saturation,&P::saturation,0,10,1,100),
           number("Value","value",&S::value,&P::value,0,10,1,100)));
  add(pair(number("Saturation rnd","random_saturation",&S::random_saturation,&P::random_saturation,0,1,1,100),
           number("Value rnd","random_value",&S::random_value,&P::random_value,0,1,1,100)));
}

bool SliceEffectControls::begin() {return gesture_.begin_effects("Edit Slice",[this] {return targets();});}

bool SliceEffectControls::submit(const core::EffectProperties& p) {return gesture_.submit_effects(p);}

void SliceEffectControls::stream(const core::EffectProperties& p) {if (!refreshing_ && begin() && submit(p)) previewed_();}

void SliceEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;if (gesture_) commit();if (begin() && submit(p)) commit();
}

void SliceEffectControls::finish(const core::ActionResult& result) {refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();}

void SliceEffectControls::commit() {gesture_.commit();}

void SliceEffectControls::cancel() {gesture_.cancel();}

void SliceEffectControls::refresh_values() {
  if (gesture_) return;const auto entries=targets();if (entries.empty()) return;
  for (const auto& update:updates_) update(entries);
  for (const auto& [widget,predicate]:visibility_)
    widget->setVisible(std::ranges::all_of(entries,[&](const auto& t) {return predicate(t.entry.slice);}));
  bindings_.refresh();
}

void SliceEffectControls::refresh() {
  if (!active_ || gesture_) return;refreshing_=true;std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
  refreshing_=false;
}

QWidget* SliceEffectControls::check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit) {
  auto* field=new MixedStateCheckBox(label,this,S{}.*member);field->setObjectName(QStringLiteral("slice.")+name);
  field->setAccessibleName(label);bind(field,std::string("slice.")+name);
  updates_.push_back([field,member](const Entries& entries) {
    const auto first=entries.front().entry.slice.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.entry.slice.*member!=first;});
    const QSignalBlocker blocker(field);field->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,edit](Qt::CheckState state) {
    if (refreshing_ || state==Qt::PartiallyChecked) return;P p;p.*edit=state==Qt::Checked;apply(properties(p));
  });return field;
}

QWidget* SliceEffectControls::reference() {
  const auto submit=[this](std::optional<core::Uuid> source) {core::EffectProperties p;p.slice_source=source;apply(p);};
  auto* field=make_object_reference_picker(editor_,this,"slice.source","Custom curve source",submit);
  bind(field,"slice.source");
  field->setToolTip("Closed filled islands in owner space; open curves are ignored. Hide open areas controls the gaps and holes outside these islands.");
  updates_.push_back([field](const Entries& entries) {
    const auto first=entries.front().entry.slice_source;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.entry.slice_source!=first;});
    field->setReference(first);field->setMixed(mixed);
  });
  return row("Curve source",field);
}

}  // namespace vecto::ui::windows
