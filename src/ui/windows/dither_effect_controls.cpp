#include "dither_effect_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "vecto/core/effect_commands.hpp"
#include "menu_button.hpp"
#include "palette_preset_menu.hpp"
#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "../field_menu_command.hpp"
#include <QtCore/QTimer>
#include <exception>

namespace vecto::ui::windows {

DitherEffectControls::DitherEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), selected_(std::move(selected)),
      changed_(std::move(changed)), previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("DitherEffectControls"); setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  dither_ = new QWidget(this); palette_ = new QWidget(this);
  layout->addWidget(dither_); layout->addWidget(palette_);
  dither_layout_ = new QVBoxLayout(dither_); dither_layout_->setContentsMargins(0,0,0,0); dither_layout_->setSpacing(5);
  palette_layout_ = new QVBoxLayout(palette_); palette_layout_->setContentsMargins(0,0,0,0); palette_layout_->setSpacing(5);
  setup_dither(); setup_palette(); hide();
}

DitherEffectControls::~DitherEffectControls() {
  for (auto* color : colors_) color->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool DitherEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void DitherEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  const auto next = effect ? effect->type : core::EffectType::unknown;
  if (next != type_) for (auto* color : colors_) color->cancelEditing();
  type_ = next;
  setVisible(type_ == core::EffectType::dither || type_ == core::EffectType::color_palette);
  dither_->setVisible(type_ == core::EffectType::dither);
  palette_->setVisible(type_ == core::EffectType::color_palette);
  refresh();
}

auto DitherEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& s : gesture_ ? gesture_.effects() : selected_(type_)) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(s.definition, s.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries,s.effect,&core::EffectEntry::id);
    if (found != entries->end() && found->type == type_) result.push_back({s,*found});
  }
  return result;
}

void DitherEffectControls::bind(QWidget* field, std::string name) {
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,name] { return addresses(name); }},
      [this] { refresh(); changed_(); },failed_,this);
}

QWidget* DitherEffectControls::row(const char* label, QWidget* field, bool palette) {
  auto* result = new QWidget(this); auto* layout = new QHBoxLayout(result);
  layout->setContentsMargins(0,0,0,0); auto* caption = new QLabel(QString::fromUtf8(label),result);
  caption->setBuddy(field); layout->addWidget(caption); layout->addWidget(field,1);
  (palette ? palette_layout_ : dither_layout_)->addWidget(result); return result;
}

void DitherEffectControls::when(QWidget* row, std::function<bool(const core::EffectEntry&)> visible) {
  visibility_.push_back({row,std::move(visible)});
}

bool DitherEffectControls::begin() {
  return gesture_.begin_effects(type_==core::EffectType::dither ? "Edit Dither" : "Edit Color Palette",
      [this]() -> const Entries& { return gesture_start_=targets(); });
}

bool DitherEffectControls::submit_to(const std::vector<core::EffectSelection>& selection, const core::EffectProperties& p) {
  return gesture_.check(editor_.effects.set_effect_properties(selection,p));
}

void DitherEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !submit_to(gesture_.effects(),p)) return;
  refresh(); previewed_();
}

void DitherEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) commit();
  if (begin() && submit_to(gesture_.effects(),p)) commit();
}

void DitherEffectControls::finish(const core::ActionResult& result) {
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}

void DitherEffectControls::commit() { number_gesture_.clear(); gesture_.commit(); }

void DitherEffectControls::cancel() { number_gesture_.clear(); gesture_.cancel(); }

bool DitherEffectControls::palette_available(const Target& target) const {
  const auto* entries=editor_.session.displayed_document().effects.effect_entries(target.selection.definition);
  // An FX node of a graph has no Style stack holding a previous Color Palette filter.
  if (!entries) return false;
  auto it=std::ranges::find(*entries,target.selection.effect,&core::EffectEntry::id);
  while (it!=entries->begin()) { --it;
    if (it->group==target.entry.group && it->enabled && it->type==core::EffectType::color_palette) return true;
  }
  return false;
}

void DitherEffectControls::refresh() {
  if (type_!=core::EffectType::dither && type_!=core::EffectType::color_palette) return;
  const auto entries=targets(); if (entries.empty()) return;
  refreshing_=true;
  if (type_==core::EffectType::color_palette) {
    int count=core::palette_capacity;
    for (const auto& target : entries) count=std::min(count,target.entry.palette.count);
    ensure_palette_colors(count);
  }
  if (!gesture_) for (const auto& update : updates_) update(entries);
  if (type_==core::EffectType::color_palette)
    for (const auto& update : color_updates_) update(entries);
  // A mixed method shows only controls meaningful to every selected filter.
  for (const auto& [widget,predicate] : visibility_)
    widget->setVisible(std::ranges::all_of(entries,[&](const auto& t) { return predicate(t.entry); }));
  // The folded method tuning shows while any of its rows applies.
  const auto* tuning = static_cast<CollapsibleAttributeSection*>(advanced_)->content()->layout();
  bool tuned=false;
  for (int i=0; i<tuning->count(); ++i)
    if (const auto* row=tuning->itemAt(i)->widget(); row && !row->isHidden()) tuned=true;
  advanced_->setVisible(tuned);
  const bool palette=type_==core::EffectType::dither && std::ranges::all_of(entries,[](const auto& t) {
    return t.entry.dither.color_mode==core::DitherColorMode::palette;
  });
  const bool available=std::ranges::all_of(entries,[this](const auto& t) { return palette_available(t); });
  source_->setItemText(0,available ? "Previous Palette Filter" : "No Palette Source");
  add_source_->setVisible(palette && !available);
  bindings_.refresh(); refreshing_=false;
}

void DitherEffectControls::setup_dither() {
  using M = core::DitherMethod;
  auto* presets = new MenuButton(this); presets->setText("Presets");
  presets->setObjectName("DitherPresets");
  auto* menu = new QMenu(presets); presets->setMenu(menu); dither_layout_->addWidget(presets);
  const auto preset = [&](const char* name, D value) {
    auto* action = menu->addAction(name);
    connect(action,&QAction::triggered,this,[this,value] { apply(properties(core::dither_patch(value))); });
  };
  D d; d.matrix=core::DitherMatrix::eight; preset("Bayer Fine",d);
  d={}; d.matrix=core::DitherMatrix::two; d.scale=4; d.levels=4; preset("Bayer Chunky",d);
  d={}; d.method=M::atkinson; d.color_mode=core::DitherColorMode::monochrome; preset("1-Bit Macintosh",d);
  d.contrast=1.35; preset("Atkinson Mono",d);
  d={}; d.method=M::blue_noise; preset("Blue Noise",d);
  d={}; d.levels=4; preset("Retro 4-Level",d);
  d={}; d.method=M::random_noise; d.animation=core::DitherAnimation::evolving; preset("Animated Noise",d);
  row("Method",combo("Method","method",&D::method,&DP::method,
      {"Bayer","Atkinson","Floyd–Steinberg","Blue Noise","Random Noise","Custom Pattern"}));
  row("Color Mode",combo("Color Mode","color_mode",&D::color_mode,&DP::color_mode,{"Levels","Palette","Monochrome"}));
  when(row("Levels",number("Levels","levels",&D::levels,&DP::levels,2,256)),
      [](const auto& e) { return e.dither.color_mode==core::DitherColorMode::levels; });
  source_=new QComboBox(this); source_->addItem("Previous Palette Filter");
  source_->setObjectName("DitherPaletteSource"); source_->setAccessibleName("Palette Source");
  when(row("Palette Source",source_),[](const auto& e) { return e.dither.color_mode==core::DitherColorMode::palette; });
  add_source_=new QPushButton("Add Color Palette Filter",this); add_source_->setObjectName("AddDitherPaletteSource");
  dither_layout_->addWidget(add_source_);
  connect(add_source_,&QPushButton::clicked,this,[this] {
    if (gesture_) commit();
    std::vector<core::EffectSelection> selections;
    for (const auto& t : targets()) selections.push_back(t.selection);
    finish(editor_.effects.add_dither_palette_source(selections));
  });
  when(row("Matrix Size",combo("Matrix Size","matrix",&D::matrix,&DP::matrix,{"2×2","4×4","8×8"})),
      [](const auto& e) { return e.dither.method==M::bayer; });
  when(row("Pattern",combo("Pattern","pattern",&D::pattern,&DP::pattern,
      {"Checker","Diagonal","Crosshatch","Dots","Lines","Clustered Pixels"})),
      [](const auto& e) { return e.dither.method==M::custom_pattern; });
  row("Amount",number("Amount","amount",&D::amount,&DP::amount,0,1,1,100));
  // Dither is the shared FX page title; Mapping follows and method tuning folds below it.
  dither_layout_->addWidget(new AttributeGroupTitle("Mapping",this));
  row("Pattern Space",combo("Pattern Space","space",&D::space,&DP::space,{"Layer","Screen"}));
  row("Scale",number("Scale","scale",&D::scale,&DP::scale,1,128,.1));
  when(row("Rotation",number("Rotation","rotation",&D::rotation,&DP::rotation,-36000,36000)),
      [](const auto& e) { return e.dither.method==M::custom_pattern; });
  auto* offset = new QWidget(this); auto* xy = new QHBoxLayout(offset); xy->setContentsMargins(0,0,0,0);
  xy->addWidget(number("X","offset_x",&D::offset_x,&DP::offset_x,-1e6,1e6));
  xy->addWidget(number("Y","offset_y",&D::offset_y,&DP::offset_y,-1e6,1e6));
  const auto patterned = [](const auto& e) { return e.dither.method==M::bayer || e.dither.method==M::custom_pattern; };
  when(row("Offset",offset),patterned);
  auto* invert = new MixedStateCheckBox("Invert Pattern",this); invert->setObjectName("dither.invert");
  invert->setAccessibleName("Invert Pattern"); dither_layout_->addWidget(invert); when(invert,patterned);
  bind(invert,"dither.invert");
  updates_.push_back([invert](const Entries& entries) {
    const bool first=entries.front().entry.dither.invert;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) { return t.entry.dither.invert!=first; });
    const QSignalBlocker blocker(invert); invert->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(invert,&QCheckBox::toggled,this,[this](bool value) { if(!refreshing_) { DP p; p.invert=value; apply(properties(p)); } });
  auto* top = dither_layout_;
  auto* advanced = new CollapsibleAttributeSection("Advanced",[this](QWidget* parent) {
    auto* body = new QWidget(parent); dither_layout_ = new QVBoxLayout(body);
    dither_layout_->setContentsMargins(0,0,0,0); dither_layout_->setSpacing(5); return body;
  },this);
  advanced->setDefaultExpanded(false); advanced_ = advanced;
  when(row("Contrast",number("Contrast","contrast",&D::contrast,&DP::contrast,0,4,.05)),
      [](const auto& e) { return e.dither.method==M::atkinson; });
  when(row("Diffusion",number("Diffusion","diffusion",&D::diffusion,&DP::diffusion,0,2,.05)),
      [](const auto& e) { return e.dither.method==M::floyd_steinberg; });
  const auto noise = [](const auto& e) { return e.dither.method==M::blue_noise || e.dither.method==M::random_noise; };
  when(row("Seed",number("Seed","seed",&D::seed,&DP::seed,0,2147483647)),noise);
  when(row("Animation",combo("Animation","animation",&D::animation,&DP::animation,{"Stable","Evolving"})),noise);
  dither_layout_ = top; top->addWidget(advanced);
}

void DitherEffectControls::cancel_palette_preview() {
  if (!palette_preview_) return;
  palette_preview_=false;
  gesture_.cancel([this](const core::ActionResult& result) {
    if (!result.ok) failed_(QString::fromStdString(result.message));
    refresh(); previewed_();
  });
}

void DitherEffectControls::setup_palette() {
  auto* presets=new MenuButton(this); presets->setText("Game Palettes");
  presets->setObjectName("ColorPalettePresets"); presets->setAccessibleName("Game Palette Presets");
  bind_attribute_help(presets);
  auto* menu=new QMenu(presets); presets->setMenu(menu);
  row("Preset",presets,true);
  connect(menu,&QMenu::aboutToShow,this,[this] { commit(); });
  populate_palette_presets(*menu,[this](const PP& patch) {
    cancel_palette_preview();
    if (!begin()) return;
    palette_preview_=true;
    stream(properties(patch));
  },[this,presets](const PP& patch) {
    cancel_palette_preview();
    ui::run_field_menu_command(presets,this,[this,patch] { apply(properties(patch)); });
  });
  connect(menu,&QMenu::aboutToHide,this,[this] {
    QTimer::singleShot(0,this,[this] { cancel_palette_preview(); });
  });
  auto* importing=new QPushButton("Load ASE Palette…",this);
  importing->setObjectName("ColorPaletteImport"); bind_attribute_help(importing);
  palette_layout_->addWidget(importing);
  connect(importing,&QPushButton::clicked,this,[this,importing] {
    ui::run_field_menu_command(importing,this,[this] {
      const auto file=run_file_browser(this,{.mode=FileBrowserMode::open,
          .title="Load Color Palette",.filters="Adobe Swatch Exchange (*.ase)"});
      if (file.isEmpty()) return;
      try { apply(properties(palette_color_patch(read_palette_ase(file)))); }
      catch (const std::exception& error) { failed_(QString::fromUtf8(error.what())); }
    });
  });
  row("Colors",number("Colors","count",&P::count,&PP::count,2,core::palette_capacity),true);
}

void DitherEffectControls::ensure_palette_colors(int count) {
  const int existing = static_cast<int>(colors_.size());
  if (count <= existing) return;
  const auto color = [&](int index, const char* name, core::Color P::* member, std::optional<core::Color> PP::* edit) {
    if (index < existing || index >= count) return;
    const auto submit = [this,edit](core::Color value) { PP p; p.*edit=value; stream(properties(p)); };
    auto* control = new CompactAppearanceColorControl(QString("Palette %1").arg(index+1),false,
        {[this] { commit(); return begin(); },submit,[this] { commit(); },[this] { cancel(); },{},{}},this,P{}.*member);
    control->setObjectName(QString::fromStdString(field_name<P>(name))); colors_.push_back(control);
    control->configureAnimation(editor_,[this,name] { return addresses(field_name<P>(name)); },
        [this] { refresh(); changed_(); },failed_);
    control->setSamplePreview([this,member,edit](core::Color value) {
      if (!begin()) return;
      for (const auto& t : gesture_start_) {
        auto sampled=value; sampled.alpha=(t.entry.palette.*member).alpha;
        PP p; p.*edit=sampled;
        if (!submit_to({t.selection},properties(p))) return;
      }
      refresh(); previewed_();
    });
    color_updates_.push_back([control,member](const Entries& entries) {
      const auto first=entries.front().entry.palette.*member;
      control->setColor(first);
      control->setMixedColor(std::ranges::any_of(entries,[&](const auto& t) { return t.entry.palette.*member!=first; }));
    });
    when(row(qPrintable(QString("Color %1").arg(index+1)),control,true),
        [index](const auto& e) { return e.palette.count>index; });
  };
#define PALETTE_COLOR(INDEX, DEFAULT) color(INDEX,"color" #INDEX,&P::color##INDEX,&PP::color##INDEX);
#include "vecto/core/palette_color_fields.inc"
#undef PALETTE_COLOR
}

}  // namespace vecto::ui::windows
