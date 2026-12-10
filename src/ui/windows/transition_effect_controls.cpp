#include "transition_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "fx_source_picker.hpp"

namespace vecto::ui::windows {

TransitionEffectControls::TransitionEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), selected_(std::move(selected)),
      changed_(std::move(changed)), previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("TransitionEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0,0,0,0);
  layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  setup(); hide();
}

TransitionEffectControls::~TransitionEffectControls() {
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool TransitionEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void TransitionEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::transition;
  setVisible(active_); if (active_) refresh();
}

auto TransitionEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::transition)) {
    const auto* effects = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto found = std::ranges::find(*effects,target.effect,&core::EffectEntry::id);
    if (found != effects->end() && found->type == core::EffectType::transition)
      result.push_back({target,*found});
  }
  return result;
}

void TransitionEffectControls::bind(QWidget* field, const std::string& name) {
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,name] { return addresses(name); }},
      [this] { refresh(); changed_(); },failed_,this);
}

core::EffectProperties TransitionEffectControls::properties(const P& patch) {
  core::EffectProperties result; result.transition = patch; return result;
}

QWidget* TransitionEffectControls::add(QWidget* widget, Predicate visible) {
  layout_->addWidget(widget);
  if (auto* title = dynamic_cast<AttributeGroupTitle*>(widget)) groups_.push_back({title,{}});
  else if (!groups_.empty()) groups_.back().second.push_back(widget);
  if (visible) visibility_.push_back({widget,std::move(visible)});
  return widget;
}

QWidget* TransitionEffectControls::row(const char* label, QWidget* field) {
  auto* result = new QWidget(this); auto* layout = new QHBoxLayout(result);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  auto* caption = new QLabel(label,result); caption->setBuddy(field);
  layout->addWidget(caption); layout->addWidget(field,1); return result;
}

QWidget* TransitionEffectControls::pair(QWidget* x, QWidget* y) {
  auto* result = new QWidget(this); auto* layout = new QHBoxLayout(result);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  layout->addWidget(x,1); layout->addWidget(y,1); return result;
}

bool TransitionEffectControls::begin() { return gesture_.begin_effects("Edit Transition",[this] { return targets(); }); }

bool TransitionEffectControls::submit(const core::EffectProperties& properties) { return gesture_.submit_effects(properties); }

void TransitionEffectControls::stream(const core::EffectProperties& properties) {
  if (refreshing_ || !begin() || !submit(properties)) return;
  previewed_();
}

void TransitionEffectControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) commit();
  if (begin() && submit(properties)) commit();
}

void TransitionEffectControls::finish(const core::ActionResult& result) {
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}

void TransitionEffectControls::commit() { gesture_.commit(); }

void TransitionEffectControls::cancel() { gesture_.cancel(); }

void TransitionEffectControls::refresh_values() {
  if (gesture_) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  // A heterogeneous mode selection exposes only its compatible intersection.
  for (const auto& [widget,predicate] : visibility_)
    widget->setVisible(std::ranges::all_of(entries,[&](const auto& t) { return predicate(t.entry.transition); }));
  for (const auto& [title,rows] : groups_)
    title->setVisible(std::ranges::any_of(rows,[](const QWidget* row) { return !row->isHidden(); }));
  if (std::ranges::all_of(entries,[](const auto& t) { return t.entry.transition.mode==Mode::noise; })) {
    std::vector<core::ScalarNoiseSettings> settings;
    for (const auto& target : entries) settings.push_back(target.entry.transition_noise);
    noise_->setMixedSettings(settings); remap_->refresh();
  }
  bindings_.refresh();
}

void TransitionEffectControls::refresh() {
  if (!active_ || gesture_) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& target : targets()) {
    structure.push_back(target.selection.definition.text()); structure.push_back(target.selection.effect.text());
  }
  if (!refresh_.update(editor_,{},std::move(structure),true))
    refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}

QWidget* TransitionEffectControls::check(const char* label, const char* name, bool S::* member, std::optional<bool> P::* edit) {
  auto* field = new MixedStateCheckBox(label,this,S{}.*member);
  field->setObjectName(QStringLiteral("transition.")+name); field->setAccessibleName(label);
  bind(field,std::string("transition.")+name);
  updates_.push_back([field,member](const Entries& entries) {
    const auto first = entries.front().entry.transition.*member;
    const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return t.entry.transition.*member != first; });
    const QSignalBlocker blocker(field);
    field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,edit](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    P patch; patch.*edit = state == Qt::Checked; apply(properties(patch));
  });
  return field;
}

QWidget* TransitionEffectControls::reference(bool image) {
  const auto name = image ? "transition.luma_source" : "transition.shape_source";
  auto* field = make_fx_source_picker(editor_,this,name,image ? "Luma map source" : "Custom curve source",
      image?&core::EffectProperties::transition_luma_source:&core::EffectProperties::transition_shape_source,
      [this](const auto& p) { apply(p); },image);
  field->setToolTip(image ? "Image brightness controls reveal order; this is not an incoming scene."
      : "Evaluated curve silhouette. Open curves use Stroke Width. None bypasses the wipe.");
  bind(field,name);
  updates_.push_back([field,image](const Entries& entries) {
    const auto value = [image](const Target& target) { return image ? target.entry.transition_luma_source : target.entry.transition_shape_source; };
    const auto first = value(entries.front());
    const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return value(t) != first; });
    field->setReference(first);field->setMixed(mixed);
  });
  return row(image ? "Map source" : "Curve source",field);
}

void TransitionEffectControls::setup() {
  add(combo("Mode","mode",&S::mode,&P::mode,
      {"Directional","Doors / Split","Shape / Iris","Radial / Clock","Pattern","Slide","Luma","Noise"}));
  // Transition is the shared FX page title.
  auto* progress = add(number("Progress","progress",&S::progress,&P::progress,0,1,1,100));
  auto* softness = add(number("Softness","softness",&S::softness,&P::softness,0,1,1,100));
  pair_property_rows(layout_,progress,softness);
  add(pair(check("Reveal content","reveal",&S::reveal,&P::reveal),
      check("Reverse","reverse",&S::reverse,&P::reverse)));
  add(new AttributeGroupTitle("Shape / Direction",this));
  add(combo("Shape","shape",&S::shape,&P::shape,
      {"Circle / Iris","Box / Rectangle","Diamond","Star","Custom Curve"}),[](const S& s) { return s.mode==Mode::shape; });
  add(combo("Pattern","pattern",&S::pattern,&P::pattern,
      {"Venetian Blinds","Comb / Split","Checkerboard","Blocks / Mosaic","Waterfall / Staggered"}),[](const S& s) { return s.mode==Mode::pattern; });
  add(combo("Luma source","luma",&S::luma,&P::luma,
      {"Linear Gradient","Radial Gradient","Input Brightness","Image Map"}),[](const S& s) { return s.mode==Mode::luma; });
  add(number("Angle","angle",&S::angle,&P::angle,-360,360));
  add(pair(number("Center X","center_x",&S::center_x,&P::center_x,-10,10,1,100),
      number("Center Y","center_y",&S::center_y,&P::center_y,-10,10,1,100)),[](const S& s) {
        return s.mode==Mode::directional || s.mode==Mode::doors || s.mode==Mode::shape || s.mode==Mode::radial ||
            (s.mode==Mode::luma && s.luma==Luma::radial_gradient);
      });
  add(number("Balance","balance",&S::balance,&P::balance,-.95,.95,1,100),[](const S& s) { return s.mode==Mode::doors; });
  add(number("Aspect","aspect",&S::aspect,&P::aspect,.01,100,.01),[](const S& s) { return s.mode==Mode::shape; });
  add(number("Segments","segments",&S::segments,&P::segments,1,64),[](const S& s) { return s.mode==Mode::radial; });
  add(pair(number("Points","points",&S::points,&P::points,3,32),
      number("Inner Radius","inner_radius",&S::inner_radius,&P::inner_radius,.01,1,1,100)),[](const S& s) {
        return s.mode==Mode::shape && s.shape==Shape::star;
      });
  add(reference(false),[](const S& s) { return s.mode==Mode::shape && s.shape==Shape::custom; });
  add(number("Stroke Width","stroke_width",&S::stroke_width,&P::stroke_width,.001,1,1,100),[this](const S& s) {
    if (s.mode!=Mode::shape || s.shape!=Shape::custom) return false;
    return std::ranges::all_of(targets(),[this](const auto& target) {
      const auto& source=target.entry.transition_shape_source;
      const auto* path=source ? editor_.session.displayed_document().find_path(*source) : nullptr;
      return path && std::ranges::any_of(path->contours,[](const auto& contour) { return !contour.closed; });
    });
  });
  add(new AttributeGroupTitle("Pattern / Timing",this));
  add(number("Columns","columns",&S::columns,&P::columns,1,256),[](const S& s) {
    return s.mode==Mode::pattern && s.pattern!=Pattern::comb;
  });
  add(number("Rows","rows",&S::rows,&P::rows,1,256),[](const S& s) {
    return s.mode==Mode::pattern && s.pattern!=Pattern::blinds;
  });
  const Predicate ordered = [](const S& s) { return s.mode==Mode::pattern &&
      (s.pattern==Pattern::mosaic || s.pattern==Pattern::waterfall); };
  add(combo("Order","order",&S::order,&P::order,
      {"Forward","Backward","Center Out","Edges In","Random"}),ordered);
  add(number("Stagger","stagger",&S::stagger,&P::stagger,0,1,1,100),[](const S& s) {
    return s.mode==Mode::pattern && s.pattern==Pattern::waterfall;
  });
  add(number("Order Randomness","random_order",&S::random_order,&P::random_order,0,1,1,100),ordered);
  add(number("Timing Variation","random_timing",&S::random_timing,&P::random_timing,0,1,1,100),ordered);
  add(number("Seed","seed",&S::seed,&P::seed,0,2147483647),ordered);
  add(new AttributeGroupTitle("Mode Details",this));
  add(number("Travel","slide_distance",&S::slide_distance,&P::slide_distance,1,10,1,100),[](const S& s) { return s.mode==Mode::slide; });
  add(reference(true),[](const S& s) { return s.mode==Mode::luma && s.luma==Luma::image; });
  add(pair(number("Contrast","luma_contrast",&S::luma_contrast,&P::luma_contrast,.01,100,.01),
      number("Bias","luma_bias",&S::luma_bias,&P::luma_bias,-1,1,1,100)),[](const S& s) { return s.mode==Mode::luma; });
  const Predicate mapped = [](const S& s) { return s.mode==Mode::luma || s.mode==Mode::noise; };
  add(number("Map Scale","map_scale",&S::map_scale,&P::map_scale,.01,100,1,100),mapped);
  add(pair(number("Map X","map_x",&S::map_x,&P::map_x,-10,10,1,100),
      number("Map Y","map_y",&S::map_y,&P::map_y,-10,10,1,100)),mapped);
  noise_ = new NoiseSettingsControl({[this] { return begin(); },
      [this](const core::ScalarNoiseSettings&) { core::EffectProperties p;
        p.transition_noise_settings=noise_->changedProperties(); stream(p); },
      [this] { commit(); },[this] { cancel(); }},this);
  noise_->setObjectName("TransitionNoiseSettings");
  const NoiseAnimationAddresses noise_addresses = [this](std::string_view field) { return addresses("noise."+std::string(field)); };
  bind_noise_animation(*noise_,editor_,noise_addresses,changed_,failed_);
  add(noise_,[](const S& s) { return s.mode==Mode::noise; });
  remap_ = new CanonicalNoiseRemapControl(editor_,noise_addresses,
      [this] { refresh(); changed_(); },previewed_,failed_,this);
  add(remap_,[](const S& s) { return s.mode==Mode::noise; });
}

}  // namespace vecto::ui::windows
