#include "delta_keyer_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "fx_source_picker.hpp"
#include "../numeric_field_factory.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
core::EffectProperties properties(core::DeltaKeyerPatch patch) {core::EffectProperties p;p.delta_keyer=patch;return p;}
}
DeltaKeyerControls::DeltaKeyerControls(core::EditorServices& editor,SelectionProvider selected,
    std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent)
    : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("DeltaKeyerEffectControls");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  auto* root=new QVBoxLayout(this);root->setContentsMargins(0,0,0,0);root->setSpacing(5);
  root->addWidget(choice("View","delta_keyer.view",{"Final","Matte","Pre Matte","Status","Tuning Ranges","Intermediate","Spill"},0,
      [](const Settings& s) {return int(s.view);},[](int v) {return Patch{.view=core::KeyerView(v)};},this));
  auto* tabs=new QTabWidget(this);tabs->setObjectName("DeltaKeyerTabs");tabs->setAccessibleName("Delta Keyer settings");
  tabs->setUsesScrollButtons(true);tabs->setDocumentMode(true);root->addWidget(tabs);
  const auto page=[&](const char* title) {
    auto* widget=new QWidget(tabs);auto* layout=new QVBoxLayout(widget);
    layout->setContentsMargins(0,6,0,0);layout->setSpacing(5);layout->setAlignment(Qt::AlignTop);
    tabs->addTab(widget,title);return layout;
  };
  const auto numbers=[&](QVBoxLayout* layout,std::initializer_list<const char*> names) {
    auto* grid=new QGridLayout;grid->setContentsMargins(0,0,0,0);grid->setHorizontalSpacing(6);grid->setVerticalSpacing(5);
    grid->setColumnStretch(0,1);grid->setColumnStretch(1,1);int index{};
    for (const auto* name:names) {
      const auto fields=core::delta_keyer_numbers();
      const auto found=std::ranges::find_if(fields,[&](const auto& f) {return std::string_view(f.name).substr(12)==name;});
      if (found!=fields.end()) {grid->addWidget(number(*found,layout->parentWidget()),index/2,index%2);++index;}
    }
    layout->addLayout(grid);
  };
  auto* key=page("Key");auto* owner=key->parentWidget();
  key->addWidget(color("Screen Color","delta_keyer.screen_color",&Settings::screen_color,owner));
  key->addWidget(choice("Screen","delta_keyer.screen",{"Automatic","Green","Blue","Red"},0,
      [](const Settings& s) {return int(s.screen);},[](int v) {return Patch{.screen=core::KeyerScreen(v)};},owner));
  numbers(key,{"gain","balance","pre_blur","clean_plate_mix"});
  auto* plate=reference("Clean Plate","delta_keyer.clean_plate",&Target::clean_plate,&core::EffectProperties::keyer_clean_plate,owner);
  plate->setToolTip("Optional screen-only artwork aligned in canvas space. Its live output supplies a per-pixel screen color; transparent areas fall back to Screen Color.");
  key->addWidget(plate);key->addWidget(color("Key Reference","delta_keyer.key_reference",&Settings::key_reference,owner));
  auto* pre=page("Pre Matte");owner=pre->parentWidget();
  pre->addWidget(boolean("Enable Pre Matte","delta_keyer.pre_matte",&Settings::pre_matte,&Patch::pre_matte,owner));
  numbers(pre,{"pre_threshold","pre_softness","pre_erode","pre_blur_radius"});
  auto* matte=page("Matte");
  numbers(matte,{"black_clip","white_clip","matte_gamma","erode_dilate","matte_blur","restore_fringe","clean_foreground","clean_background"});
  auto* fringe=page("Fringe");owner=fringe->parentWidget();
  fringe->addWidget(choice("Despill","delta_keyer.spill",{"None","Rare","Medium","Strong","Extreme"},2,
      [](const Settings& s) {return int(s.spill);},[](int v) {return Patch{.spill=core::KeyerSpill(v)};},owner));
  numbers(fringe,{"spill_strength","spill_balance","spill_luma","edge_mix","fringe_size","fringe_gamma"});
  fringe->addWidget(boolean("Use Key Reference","delta_keyer.lock_balance",&Settings::lock_balance,&Patch::lock_balance,owner));
  auto* spill_color=color("Spill Reference","delta_keyer.spill_reference",&Settings::spill_reference,owner);fringe->addWidget(spill_color);
  updates_.push_back([spill_color](const Entries& entries) {spill_color->setEnabled(!std::ranges::all_of(entries,[](const auto& t) {return t.settings.lock_balance;}));});
  fringe->addWidget(choice("Edge Color","delta_keyer.replace",{"Recovered","Source","Solid Color","Color with Shading"},0,
      [](const Settings& s) {return int(s.replace);},[](int v) {return Patch{.replace=core::KeyerReplace(v)};},owner));
  fringe->addWidget(color("Replacement","delta_keyer.edge_color",&Settings::edge_color,owner));
  auto* tuning=page("Tuning");owner=tuning->parentWidget();
  tuning->addWidget(boolean("Use Key Tuning for Spill","delta_keyer.lock_tuning",&Settings::lock_tuning,&Patch::lock_tuning,owner));
  numbers(tuning,{"key_shadows","spill_shadows","key_midtones","spill_midtones","key_highlights","spill_highlights","range_low","range_high","range_softness"});
  auto* masks=page("Masks");owner=masks->parentWidget();
  masks->addWidget(choice("Source Alpha","delta_keyer.source_alpha",{"Multiply","Ignore","Add","Subtract"},0,
      [](const Settings& s) {return int(s.source_alpha);},[](int v) {return Patch{.source_alpha=core::KeyerAlpha(v)};},owner));
  masks->addWidget(reference("Solid Matte","delta_keyer.solid_source",&Target::solid_source,&core::EffectProperties::keyer_solid_source,owner));
  masks->addWidget(boolean("Invert Solid","delta_keyer.invert_solid",&Settings::invert_solid,&Patch::invert_solid,owner));
  masks->addWidget(choice("Solid Channel","delta_keyer.solid_luminance",{"Alpha","Luminance"},0,
      [](const Settings& s) {return int(s.solid_luminance);},[](int v) {return Patch{.solid_luminance=v!=0};},owner));
  masks->addWidget(reference("Garbage Matte","delta_keyer.garbage_source",&Target::garbage_source,&core::EffectProperties::keyer_garbage_source,owner));
  masks->addWidget(boolean("Invert Garbage","delta_keyer.invert_garbage",&Settings::invert_garbage,&Patch::invert_garbage,owner));
  masks->addWidget(choice("Garbage Channel","delta_keyer.garbage_luminance",{"Alpha","Luminance"},0,
      [](const Settings& s) {return int(s.garbage_luminance);},[](int v) {return Patch{.garbage_luminance=v!=0};},owner));
  hide();
}
void DeltaKeyerControls::bind(QWidget* field,const char* property) {
  const std::string id(property);field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,id] {return addresses(id);},.property=id},
      [this] {refresh();changed_();},failed_,this);
}
QWidget* DeltaKeyerControls::number(const core::DeltaKeyerNumber& spec,QWidget* parent) {
  const double scale=spec.display_scale;const Settings defaults;
  auto* wrapper=ui::make_numeric_field(spec.label,(defaults.*spec.member)*scale,
      {.accessible_name=QString("Delta Keyer ")+spec.label,.minimum=spec.minimum*scale,.maximum=spec.maximum*scale,
       .decimals=scale==100?1:2,.step=1,.suffix=scale==100?"%":""},parent);
  auto* field=wrapper->editor();bind(field,spec.name);field->setToolTip(spec.tip);
  updates_.push_back([field,spec,scale](const Entries& entries) {
    const auto first=entries.front().settings.*spec.member;
    set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*spec.member!=first;}),first*scale);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,spec,scale](double v) {
    if (!refreshing_) {Patch p;p.*spec.patch=v/scale;stream(properties(p));}
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] {gesture_.commit();});
  field->setEditingCanceledCallback([this] {gesture_.cancel();});return wrapper;
}
QWidget* DeltaKeyerControls::choice(const char* label,const char* property,QStringList options,int initial,
    std::function<int(const Settings&)> read,std::function<Patch(int)> edit,QWidget* parent) {
  auto* row=new QWidget(parent);auto* layout=new QHBoxLayout(row);layout->setContentsMargins(0,0,0,0);layout->setSpacing(6);
  auto* field=new QComboBox(row);field->addItems(options);initialize_property(field,initial);
  field->setAccessibleName(QString("Delta Keyer ")+label);field->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  bind(field,property);layout->addWidget(new QLabel(label,row));layout->addWidget(field,1);
  updates_.push_back([field,read=std::move(read)](const Entries& entries) {
    const int first=read(entries.front().settings);
    set_combo_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return read(t.settings)!=first;}),first);
  });
  connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit=std::move(edit)](int index) {
    if (!refreshing_ && index>=0) apply(properties(edit(index)));
  });return row;
}
QWidget* DeltaKeyerControls::boolean(const char* label,const char* property,bool Settings::*member,
    std::optional<bool> Patch::*patch,QWidget* parent) {
  auto* field=new MixedStateCheckBox(label,parent,Settings{}.*member);bind(field,property);
  field->setAccessibleName(QString("Delta Keyer ")+label);
  updates_.push_back([field,member](const Entries& entries) {
    const bool first=entries.front().settings.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;});
    const QSignalBlocker blocker(field);field->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,patch](Qt::CheckState state) {
    if (!refreshing_ && state!=Qt::PartiallyChecked) {Patch p;p.*patch=state==Qt::Checked;apply(properties(p));}
  });return field;
}
QWidget* DeltaKeyerControls::reference(const char* label,const char* property,std::optional<core::Uuid> Target::*member,
    std::optional<std::optional<core::Uuid>> core::EffectProperties::*patch,QWidget* parent) {
  auto* field=make_fx_source_picker(editor_,parent,property,label,patch,[this](const auto& p) { apply(p); });
  field->setLabels(label,QString("%1: None").arg(label),QString("Pick or drop %1 artwork").arg(label),QString("Clear %1").arg(label));
  bind(field,property);
  updates_.push_back([field,member](const Entries& entries) {
    const auto first=entries.front().*member;field->setReference(first);
    field->setMixed(std::ranges::any_of(entries,[&](const auto& t) {return t.*member!=first;}));
  });return field;
}
} // namespace vecto::ui::windows
