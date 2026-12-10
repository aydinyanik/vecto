#include "brush_settings.hpp"
#include "attribute_help.hpp"
#include "brush_thumbnail_store.hpp"
#include "idle_prebuilder.hpp"
#include "ui_icons.hpp"

namespace vecto::ui::windows {

const core::BrushMapping* BrushSettings::mappingValue(const core::AppearanceEntry& entry,const std::string& mapping) const {
  const auto field=resolvedField(entry,mapping+"control");
  return field.empty() ? nullptr : core::brush_mapping(entry.brush_behavior.get(),field.substr(0,field.size()-7));
}

core::ActionResult BrushSettings::editCurve(const std::string& mapping,const std::vector<core::SplineProfilePoint>& points,bool streaming) {
  const auto* old=mappingValue(draft_,mapping);if(!old)return {false,"Brush mapping is unavailable"};
  const auto field=resolvedField(draft_,mapping+"control");const auto prefix=field.substr(0,field.size()-7);
  core::AppearanceProperties patch;
  bool topology=old->curve.size()!=points.size();
  if(!topology)for(std::size_t i=0;i<points.size();++i)topology|=points[i].id!=old->curve[i].id;
  if(topology) {
    core::BrushStructureEdit edit;edit.action=core::BrushStructureAction::curve;edit.mapping=prefix;edit.points=points;
    for(const auto& point:old->curve)edit.previous_points.push_back(point.id);
    patch.brush_structure.push_back(std::move(edit));
  }
  for(const auto& point:points) {
    const auto prior=std::ranges::find(old->curve,point.id,&core::SplineProfilePoint::id);
    if(prior==old->curve.end())continue;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(point.MEMBER!=prior->MEMBER)patch.brush_edits.push_back({prefix+"curve.point."+point.id.text()+'.'+ID,point.MEMBER});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  }
  return change(patch,streaming) ? core::ActionResult{true,{}} : core::ActionResult{false,"Unable to edit this brush curve"};
}

SplineProfileEditor* BrushSettings::mappingCurve(QWidget* parent,const QString& label,const std::string& mapping) {
  auto* graph=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::noise,{},mapping,
      core::brush_curve_default(),0,1,{},[this](auto){bindings_.refresh();},[this]{refresh();},
      [this]{bindings_.refresh();},callbacks_.failed,parent,
      [this,mapping](const auto& points,bool streaming){return editCurve(mapping,points,streaming);},core::brush_curve_default());
  graph->setObjectName(QStringLiteral("BrushBezier_%1").arg(QString::fromStdString(mapping)));
  graph->setMinimumHeight(145);graph->setFixedHeight(160);
  graph->setGestureCallbacks({[this]{return beginGesture();},[this]{finish();},[this]{cancel();}});
  auto* key=bindings_.leading(editor_,graph,{.animatable=true,.label=label+QStringLiteral(" Bézier response"),
    .addresses=[this,mapping,graph] {
      std::vector<core::AnimationPropertyAddress> result;const auto* value=mappingValue(draft_,mapping);if(!value)return result;
      for(const auto& id:graph->selected_point_ids()) {
        const auto found=std::ranges::find(value->curve,id,&core::SplineProfilePoint::id);if(found==value->curve.end())continue;
        const auto index=std::size_t(found-value->curve.begin());
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,index,value->curve.size())) {auto part=addresses(mapping+"curve.point."+id.text()+'.'+ID);result.insert(result.end(),part.begin(),part.end());}
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
      }
      return result;
    }},[this]{refresh();notify();},callbacks_.failed,graph);if(key)key->hide();
  gate(graph,mapping+"curve");
  updates_.push_back([this,graph,mapping] {
    const auto* value=mappingValue(draft_,mapping);graph->setEnabled(value!=nullptr);if(!value)return;
    graph->setProfile(value->curve);bool mixed=false,different_counts=false;
    auto shared_count=value->curve.size();
    if(!pending_changes_)for(const auto& target:targets())if(const auto* entry=selected_brush_entry(editor_.session.displayed_document(),target)) {
      const auto* other=mappingValue(*entry,mapping);mixed|=!other || other->curve!=value->curve;
      if(other) {shared_count=std::min(shared_count,other->curve.size());different_counts|=other->curve.size()!=value->curve.size();}
    }
    graph->setCorrespondingPointCount(shared_count,different_counts);
    graph->setProperty("vectoMixed",mixed);
  });
  return graph;
}

void BrushSettings::mappingInputs(QVBoxLayout* layout,QWidget* panel,const std::string& mapping) {
  auto* inputs=new QWidget(panel);auto* fields=row(inputs);layout->addWidget(inputs);
  auto* range_label=new QLabel(inputs);fields->addWidget(range_label);
  auto* range=makeNumber(QStringLiteral("Input range"),mapping+"input_range",.001,1000000,1000,1,{},inputs);fields->addWidget(range);
  auto* cycles_label=new QLabel(QStringLiteral("Cycles"),inputs);fields->addWidget(cycles_label);
  auto* cycles=makeNumber(QStringLiteral("Input cycles"),mapping+"cycles",.01,1000,1,1,{},inputs);fields->addWidget(cycles);
  auto* phase_label=new QLabel(QStringLiteral("Phase"),inputs);fields->addWidget(phase_label);
  auto* phase=makeNumber(QStringLiteral("Input phase"),mapping+"phase",-1000000,1000000,0,1,{},inputs);fields->addWidget(phase);fields->addStretch();
  updates_.push_back([=,this] {
    const auto* value=mappingValue(draft_,mapping);const auto mode=value ? value->control:core::BrushControl::none;
    const bool ranged=mode==core::BrushControl::distance || mode==core::BrushControl::velocity;
    const bool periodic=mode==core::BrushControl::sine_wave || mode==core::BrushControl::custom_curve;
    const bool noisy=mode==core::BrushControl::noise;
    range_label->setText(mode==core::BrushControl::velocity ? QStringLiteral("Velocity at 100% (px/s)"):QStringLiteral("Distance at 100% (px)"));
    range_label->setVisible(ranged);range->setVisible(ranged);cycles_label->setVisible(periodic);cycles->setVisible(periodic);
    phase_label->setVisible(periodic || noisy);phase->setVisible(periodic || noisy);inputs->setVisible(ranged || periodic || noisy);
  });
  mappingNoiseSettings(layout,panel,mapping,false);
  auto* variation=new QWidget(panel);auto* variation_row=row(variation);
  variation_row->addWidget(new QLabel(QStringLiteral("Variation method"),variation));
  variation_row->addWidget(makeMode<core::BrushVariationMethod>(QStringLiteral("Variation method"),mapping+"variation_method",variation));
  auto* hint=new QLabel(QStringLiteral("Smooth noise varies continuously; Scale controls the size of its changes."),variation);
  hint->setWordWrap(true);variation_row->addWidget(hint,1);layout->addWidget(variation);
  mappingNoiseSettings(layout,panel,mapping,true);
}

void BrushSettings::mappingNoiseSettings(QVBoxLayout* layout,QWidget* panel,const std::string& mapping,bool variation) {
  const auto prefix=mapping+(variation ? "variation_noise.":"noise.");
  auto* host=new QWidget(panel);auto* host_layout=new QVBoxLayout(host);host_layout->setContentsMargins(0,0,0,0);layout->addWidget(host);
  auto noise=std::make_shared<QPointer<NoiseSettingsControl>>();
  updates_.push_back([=,this] {
    const auto* value=mappingValue(draft_,mapping);
    const bool visible=value && (variation ? value->variation_method==core::BrushVariationMethod::smooth_noise:value->control==core::BrushControl::noise);
    host->setVisible(visible);if(!visible || !panel->isVisible())return;
    if(!*noise) {
      *noise=new NoiseSettingsControl({.begin_gesture=[this]{return beginGesture();},
        .changed=[this,noise,prefix](const auto&) {
           core::AppearanceProperties patch;const auto changed=(*noise)->changedProperties();
#define NOISE_FIELD(MEMBER,LOW,HIGH) if(changed.MEMBER)patch.brush_edits.push_back({resolvedField(draft_,prefix+#MEMBER),core::brush_component_value(*changed.MEMBER)});
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
          change(patch,true);
        },.finish_gesture=[this]{finish();},.cancel_gesture=[this]{cancel();}},host);
      host_layout->addWidget(*noise);
      (*noise)->useLogicalDomain();
      (*noise)->show();
      (*noise)->setObjectName(QString::fromStdString("BrushNoise_"+prefix));
      (*noise)->configureLeadingWidgets([this,prefix](std::string_view field,QWidget* control,QWidget*)->QWidget* {
        control->setObjectName(QString::fromStdString("Brush_"+prefix+std::string(field)));
        bind(control,prefix+std::string(field),QStringLiteral("Brush noise ")+pretty(field));return nullptr;
      },[this]{if(!loading_)bindings_.refresh();}); // refresh() rebinds once at its end
    }
    std::vector<core::ScalarNoiseSettings> settings;
    if(!pending_changes_)for(const auto& target:targets())if(const auto* entry=selected_brush_entry(editor_.session.displayed_document(),target))if(const auto* other=mappingValue(*entry,mapping))settings.push_back(variation ? other->variation_noise:other->noise);
    if(settings.empty())settings.push_back(variation ? value->variation_noise:value->noise);(*noise)->setMixedSettings(settings);
  });
}

void BrushSettings::page(const char* name,const char16_t* icon) {
  auto glyph=ui_icon(QStringView(icon),{22,22},QByteArrayLiteral("#CCCCCC"));
  glyph.addPixmap(ui_icon_pixmap(QStringView(icon),{22,22},QByteArrayLiteral("#000000"),devicePixelRatioF()),QIcon::Selected);
  auto* item=new QListWidgetItem(glyph,QString::fromUtf8(name),navigation_);
  item->setSizeHint({164,48});
  auto* scroll=new QScrollArea(pages_); scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
  scroll->setStyleSheet(standard_scrollbar_theme());
  auto* body=new QWidget(scroll); body->setMinimumWidth(780); scroll->setWidget(body); pages_->addWidget(scroll);
  form_=new QFormLayout(body); form_->setContentsMargins(12,8,12,12); form_->setSpacing(5);
  form_->setSizeConstraint(QLayout::SetMinimumSize);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow); form_->setFormAlignment(Qt::AlignTop);
  auto* title=new QLabel(QString::fromUtf8(name),body); title->setStyleSheet(QStringLiteral("font-size:21px;color:#EEEEE9;padding:2px 0 7px;"));
  form_->addRow(title);
}

void BrushSettings::createUi() {
  setWindowTitle(QStringLiteral("Brush Settings")); setObjectName(QStringLiteral("BrushSettings"));
  setMinimumSize(960,600); resize(1160,770);
  if(screen())resize(std::min(width(),screen()->availableGeometry().width()-40),std::min(height(),screen()->availableGeometry().height()-60));
  setPalette(product_palette());
  // The application sheet already applies the product theme; repeating it here
  // would match every control in the dialog against it twice.
  set_themed_style_sheet(*this, QStringLiteral(
      "QDialog#BrushSettings{background:#1D1E1C;}"
      "QListWidget#BrushNavigation{background:#22231F;border:1px solid #3A3A3A;border-radius:5px;outline:0;padding:0;}"
      "QListWidget#BrushNavigation::item{padding:8px 14px;border-radius:4px;color:#CCCCCC;}"
      "QListWidget#BrushNavigation::item:selected{background:#C88140;color:#171815;}"
      "QListWidget#BrushNavigation::item:hover:!selected{background:#30312D;}"
      "QStackedWidget#BrushPages{border:1px solid #3A3A3A;border-radius:5px;}"
      "QWidget#BrushColumnHeader{background:#292A26;border-radius:4px;color:#B8B9B2;}"
      "QWidget#BrushColumnHeader QLabel,QWidget#BrushMappingPanel QLabel{background:transparent;}"
      "QListWidget#BrushTextureLayers{background:#191A18;border:1px solid #3A3A3A;border-radius:4px;outline:0;}"
      "QListWidget#BrushTextureLayers::item{border-bottom:1px solid #33352F;}"
      "QListWidget#BrushTextureLayers::item:selected{background:#3B3027;border:1px solid #A86E3C;}"
      "QWidget#BrushTextureRow,QWidget#BrushTextureRow QLabel,QWidget#BrushTextureRow QCheckBox{background:transparent;}"
      "QWidget#BrushMappingPanel{background:#20211E;border:1px solid #3A3A3A;border-left:3px solid #C88140;border-radius:4px;}"
      "QPushButton#BrushResetCurve{color:#D99550;padding:6px;border:0;}"
      "QToolButton#BrushFittingChoice{min-height:56px;padding:4px;}"
      "QSlider::groove:horizontal{height:6px;background:#3A3B36;border-radius:3px;}"
      "QSlider::sub-page:horizontal{background:#C88140;border-radius:3px;}"
      "QSlider::handle:horizontal{width:14px;height:14px;margin:-6px 0;background:#EEEEE8;border:2px solid #C88140;border-radius:9px;}"
      "QPushButton#BrushSavePreset{background:#C88140;color:#151613;border:0;border-radius:4px;padding:9px 24px;}"
      "QPushButton#BrushSavePreset:hover{background:#DEA05E;}"));
  auto* outer=new QVBoxLayout(this); outer->setContentsMargins(14,10,14,12); outer->setSpacing(10);
  auto* titlebar=new QWidget(this);titlebar_=titlebar;titlebar->setObjectName(QStringLiteral("BrushTitleBar"));titlebar->installEventFilter(this);auto* title=row(titlebar);
  auto* brush_icon=new QLabel(titlebar); brush_icon->setPixmap(ui_icon(u"paintbrush",{26,26},QByteArrayLiteral("#D99550")).pixmap(26,26));
  title->addWidget(brush_icon);
  brush_icon->setAttribute(Qt::WA_TransparentForMouseEvents);
  auto* heading=new QLabel(QStringLiteral("Brush Settings"),titlebar); heading->setStyleSheet(QStringLiteral("font-size:23px;color:#EEEEE9;"));
  title->addWidget(heading,1);
  heading->setAttribute(Qt::WA_TransparentForMouseEvents);
  close_button_=new QToolButton(titlebar);close_button_->setObjectName(QStringLiteral("BrushClose"));
  close_button_->setIcon(ui_icon(u"x",{20,20},QByteArrayLiteral("#999C92")));close_button_->setIconSize({20,20});close_button_->setFixedSize(28,28);
  close_button_->setAccessibleName(QStringLiteral("Close Brush Settings"));close_button_->setToolTip(close_button_->accessibleName());
  close_button_->setStyleSheet(QStringLiteral("QToolButton,QToolButton:hover,QToolButton:pressed,QToolButton:focus{border:0;background:transparent;padding:0;}"));
  close_button_->installEventFilter(this);title->addWidget(close_button_);connect(close_button_,&QToolButton::clicked,this,[this]{close();});
  outer->addWidget(titlebar);
  auto* identity=new QWidget(this);auto* identity_row=row(identity);
  identity_row->addWidget(new QLabel(QStringLiteral("Name:"),identity));
  name_=new QLineEdit(identity); name_->setAccessibleName(QStringLiteral("Preset name"));name_->setObjectName(QStringLiteral("BrushPresetName"));
  name_->setMaxLength(256);initialize_property(name_,QStringLiteral("New Brush"));identity_row->addWidget(name_,1);
  identity_row->addSpacing(30);identity_row->addWidget(new QLabel(QStringLiteral("Brush type:"),identity));
  auto* family=makeMode<core::BrushFamily>(QStringLiteral("Brush type"),"brush_family",identity);family->setMinimumWidth(190);
  const std::array<const char*,7> family_names{"Standard Stroke","Basic Brush","Calligraphic Brush","Art Brush","Pattern Brush","Scatter Brush","Textured Brush"};
  for(int i=0;i<family->count();++i)family->setItemText(i,QString::fromUtf8(family_names[std::size_t(i)]));identity_row->addWidget(family);
  outer->addWidget(identity);
  auto* preview_panel=new BrushPreviewPanel(this);preview_panel->setFixedHeight(140);preview_=preview_panel->pad();outer->addWidget(preview_panel);
  auto* middle=new QWidget(this);auto* middle_row=row(middle);outer->addWidget(middle,1);
  navigation_=new QListWidget(middle);navigation_->setObjectName(QStringLiteral("BrushNavigation"));navigation_->setFixedWidth(168);
  navigation_->setIconSize({22,22});navigation_->setAccessibleName(QStringLiteral("Brush settings sections"));middle_row->addWidget(navigation_);
  pages_=new QStackedWidget(middle);pages_->setObjectName(QStringLiteral("BrushPages"));middle_row->addWidget(pages_,1);
  page("Shape",u"spline");columns();
  channel("Size","stroke_width",.01,10000,24,1," px",core::kBrushSizeChannel);
  channel("Angle","brush_angle",-360000,360000,0,1,"°",core::kBrushAngleChannel);
  channel("Flattening","brush_flattening",0,99,0,100," %",core::kBrushFlatteningChannel);
  mode<core::BrushTip>("Tip shape","brush_tip");
  tipImageControls();
  check("Random start angle","brush_angle_randomize",false);
  check("Follow stroke direction","brush_follow_path",true);
  check("Scale brush with object","brush_scale_with_object",true);
  // Each page's controls cost tens of milliseconds to build and polish: build them
  // in idle units so no single unit stalls the UI thread for the whole dialog.
  pending_pages_.push_back([this] {
    page("Stroke",u"activity");
    fittingControls();endTileControls();columns();
    channel("Spacing","brush_spacing",.2,1000,10,100," %",core::kBrushSpacingChannel);
    channel("Start taper","brush_taper_start",0,100,0,100," %",core::kBrushTaperStartChannel);
    channel("End taper","brush_taper_end",0,100,0,100," %",core::kBrushTaperEndChannel);
    check("Link end taper to start","brush_taper_linked",false);
    number("Taper opacity","brush_taper_opacity",0,100,0,100," %");
    number("Tip sharpness","brush_taper_sharpness",0,100,0,100," %");
    number("Taper pressure","brush_taper_pressure",0,100,0,100," %");
    headingDrawing();
  });
  pending_pages_.push_back([this] {
    page("Dynamics",u"sliders-horizontal");columns("Amount");
    channel("Scatter X","brush_scatter_x",0,1000,0,100," %",core::kBrushScatterXChannel);
    channel("Scatter Y","brush_scatter",0,1000,0,100," %",core::kBrushScatterYChannel);
    number("Shape count","brush_shape_count",1,16,1)->setDecimals(0);
    number("Count jitter","brush_shape_count_jitter",0,100,0,100," %");
    number("Flip X jitter","brush_flip_x_jitter",0,100,0,100," %");
    number("Flip Y jitter","brush_flip_y_jitter",0,100,0,100," %");
    mode<core::BrushVariants>("Artwork variants","brush_variants");
  });
  pending_pages_.push_back([this] {
    page("Texture",u"grip");textureControls();
  });
  pending_pages_.push_back([this] {
    page("Dual Brush",u"blend");dualControls();
  });
  pending_pages_.push_back([this] {
    page("Color",u"droplet");colorControls();
  });
  pending_pages_.push_back([this] {
    page("Rendering",u"layers");renderingControls();
  });
  pending_pages_.push_back([this] {
    page("Wet Media",u"palette");wetControls();
  });
  pending_pages_.push_back([this] {
    page("Pen",u"pencil");penControls();
  });
  connect(navigation_,&QListWidget::currentRowChanged,this,[this](int page){finish();pages_->setCurrentIndex(page);});
  navigation_->setCurrentRow(0);
  auto* footer=new QWidget(this);auto* footer_row=row(footer);outer->addWidget(footer);
  live_=new QCheckBox(QStringLiteral("Live preview"),footer);live_->setChecked(true);live_->setObjectName(QStringLiteral("BrushLivePreview"));footer_row->addWidget(live_);
  connect(live_,&QCheckBox::toggled,this,[this](bool live){finish();if(live && pending_changes_)applyPending();});
  auto* reset=new QPushButton(QStringLiteral("Reset"),footer);reset->setMinimumWidth(100);footer_row->addWidget(reset);
  connect(reset,&QPushButton::clicked,this,[this]{finish();change(core::brush_properties(factory_),false);refresh();});
  footer_row->addStretch();
  auto* cancel_button=new QPushButton(QStringLiteral("Discard"),footer);cancel_button->setObjectName(QStringLiteral("BrushCancel"));cancel_button->setMinimumWidth(120);footer_row->addWidget(cancel_button);
  connect(cancel_button,&QPushButton::clicked,this,[this]{if(cancelSession())hide();});
  auto* save=new QPushButton(QStringLiteral("Save Brush"),footer);save->setObjectName(QStringLiteral("BrushSavePreset"));save->setMinimumWidth(145);footer_row->addWidget(save);
  save->setIcon(ui_icon(u"save",{18,18},QByteArrayLiteral("#000000")));save->setIconSize({18,18});
  connect(save,&QPushButton::clicked,this,[this]{saveBrush();});
  for(std::size_t i=0;i<pending_pages_.size();++i)
    IdlePrebuilder::shared().enqueue(this,[this]{
      if(pending_pages_.empty())return;
      auto build=std::move(pending_pages_.front());pending_pages_.pop_front();build();
    });
}

void BrushSettings::buildPages() {
  while(!pending_pages_.empty()){auto build=std::move(pending_pages_.front());pending_pages_.pop_front();build();}
}

void BrushSettings::fittingControls() {
  auto* choices=new QWidget(form_->parentWidget());auto* layout=row(choices);
  const std::array<const char*,3> names{"Stretch to fit","Preserve proportions","Stretch between guides"};
  const std::array<const char*,3> values{"stretch","proportional","guides"};
  for(std::size_t i=0;i<names.size();++i) {
    auto* button=new QToolButton(choices);button->setObjectName(QStringLiteral("BrushFittingChoice"));button->setText(QString::fromUtf8(names[i]));button->setAccessibleName(button->text());
    button->setIcon(brush_fitting_icon(core::BrushFitting(i)));button->setIconSize({160,28});button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    button->setCheckable(true);button->setMinimumHeight(64);button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);layout->addWidget(button,1);
    bind_property_default(button,0,[this](double){setValue("brush_fitting",std::string("stretch"),false);});
    bind(button,"brush_fitting",button->text());
    connect(button,&QToolButton::clicked,this,[this,value=std::string(values[i])]{setValue("brush_fitting",value,false);});
    updates_.push_back([this,button,i]{const QSignalBlocker block(button);button->setChecked(!mixed("brush_fitting") && std::size_t(draft_.brush_fitting)==i);});
  }
  form_->addRow(QStringLiteral("Fitting"),choices);
  fitting_preview_=new BrushPreview(form_->parentWidget());fitting_preview_->setObjectName(QStringLiteral("BrushFittingGuides"));
  fitting_preview_->setFixedHeight(92);fitting_preview_->setGuidesVisible(true);fitting_preview_->setFocusPolicy(Qt::StrongFocus);
  fitting_preview_->setToolTip(QStringLiteral("Drag the in and out guides to define the source region that stretches"));
  fitting_preview_->guidesEdited=[this](int index,double value){setValue(index ? "brush_guide_end":"brush_guide_start",value,true);};
  fitting_preview_->finished=[this]{finish();};fitting_preview_->canceled=[this]{cancel();};fitting_preview_->selectionChanged=[this]{bindings_.refresh();};
  bind_property_reset(fitting_preview_,[this] {
    const core::AppearanceEntry defaults;
    const bool end=fitting_preview_->selectedGuide()!=0;
    setValue(end ? "brush_guide_end":"brush_guide_start",end ? defaults.brush_guide_end:defaults.brush_guide_start,false);
  });
  auto* guide_key=bindings_.leading(editor_,fitting_preview_,{.animatable=true,.label=QStringLiteral("Stretch guide"),
      .addresses=[this]{return addresses(fitting_preview_->selectedGuide() ? "brush_guide_end":"brush_guide_start");}},
      [this]{refresh();notify();},callbacks_.failed,fitting_preview_);if(guide_key)guide_key->hide();
  gate(fitting_preview_,"brush_guide_start");
  form_->addRow(fitting_preview_);
  auto* direction=new QWidget(form_->parentWidget());auto* directions=row(direction);
  const std::array<const char16_t*,4> icons{u"arrow-right",u"arrow-left",u"arrow-up",u"arrow-down"};
  for(std::size_t i=0;i<icons.size();++i) {
    auto* button=new QToolButton(direction);button->setIcon(ui_icon(QStringView(icons[i])));button->setCheckable(true);button->setFixedSize(42,30);
    const auto mode=core::brush_modes<core::BrushDirection>()[i];button->setAccessibleName(QStringLiteral("Brush direction ")+pretty(mode.second));button->setToolTip(button->accessibleName());
    bind_property_default(button,0,[this](double){setValue("brush_direction",std::string("right"),false);});
    bind(button,"brush_direction",button->accessibleName());directions->addWidget(button);
    connect(button,&QToolButton::clicked,this,[this,value=std::string(mode.second)]{setValue("brush_direction",value,false);});
    updates_.push_back([this,button,i]{const QSignalBlocker block(button);button->setChecked(!mixed("brush_direction") && std::size_t(draft_.brush_direction)==i);});
  }
  directions->addSpacing(14);directions->addWidget(makeCheck(QStringLiteral("Flip along"),"brush_flip_along",false,direction));
  directions->addWidget(makeCheck(QStringLiteral("Flip across"),"brush_flip_across",false,direction));directions->addStretch();form_->addRow(QStringLiteral("Direction"),direction);
  auto* guides=new QWidget(form_->parentWidget());auto* guide_row=row(guides);
  guide_row->addWidget(new QLabel(QStringLiteral("Start"),guides));guide_row->addWidget(makeNumber(QStringLiteral("Stretch start guide"),"brush_guide_start",0,100,15,100,QStringLiteral(" %"),guides));
  guide_row->addWidget(new QLabel(QStringLiteral("End"),guides));guide_row->addWidget(makeNumber(QStringLiteral("Stretch end guide"),"brush_guide_end",0,100,85,100,QStringLiteral(" %"),guides));
  form_->addRow(QStringLiteral("Stretch guides"),guides);
  auto* guides_label=form_->labelForField(guides);
  updates_.push_back([this,guides,guides_label]{const bool visible=draft_.brush_fitting==core::BrushFitting::guides;guides->setVisible(visible);guides_label->setVisible(visible);});
}

void BrushSettings::headingDrawing() {
  heading("Drawing");
  smoothing_=new ui::ScrubbableDoubleSpinBox(form_->parentWidget());smoothing_->setObjectName(QStringLiteral("BrushSmoothing"));
  smoothing_->setAccessibleName(QStringLiteral("Curve fitting smoothing"));smoothing_->setRange(0,100);smoothing_->setSuffix(QStringLiteral(" %"));
  smoothing_->setToolTip(QStringLiteral("Smooths the fitted curve after drawing. Higher values simplify small wobbles; Lazy radius stabilizes the pointer while drawing."));
  smoothing_->setDecimals(1);smoothing_->setDefaultValue(25);smoothing_->setScrubStep(.5);smoothing_->setRangeIndicatorVisible(true);form_->addRow(QStringLiteral("Curve fitting"),smoothing_);
  connect(smoothing_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){if(!loading_ && callbacks_.set_smoothing)callbacks_.set_smoothing(value/100);});
}

bool BrushSettings::colorMixed() const {
  std::optional<core::Color> first;
  for(const auto& address:addresses("color"))if(const auto color=colorValue(address)) {
    if(first && *first!=*color)return true;first=*color;
  }
  return false;
}

void BrushSettings::colorControls() {
  mode<core::BrushColorization>("Colorization","brush_colorization");
  color_=new CompactAppearanceColorControl(QStringLiteral("BrushStroke"),false,{
      .begin_sampling=[this]{finish();return beginGesture();},.preview=[this](core::Color color){core::AppearanceProperties patch;patch.color=color;change(patch,true);},
      .commit=[this]{finish();},.cancel=[this]{cancel();}},form_->parentWidget(),factory_.color);
  color_->configureAnimation(editor_,[this]{return addresses("color");},[this]{refresh();notify();},callbacks_.failed,{
      .value=[this](const auto& address){return colorValue(address);},
      .component=[this](const auto& address,core::ColorAnimationComponent channel)->std::optional<double> {
        if(color_edits_.empty())return {};
        const auto value=stagedColor(address);if(!value)return {};
        if(channel!=core::ColorAnimationComponent::hue)return core::color_component_value(value->first,channel);
        bool explicit_hue{};
        for(const auto& edit:color_edits_) {
          if(const auto* replacement=std::get_if<core::Color>(&edit))explicit_hue=core::animation_oklch(*replacement).chroma>=1e-6;
          else if(const auto* component=std::get_if<ColorComponentEdit>(&edit);
              component && component->component==core::ColorAnimationComponent::hue)explicit_hue=true;
        }
        return explicit_hue ? std::optional{value->second}:std::nullopt;
      },
      .edit_component=[this](const auto& selected,auto channel,double value,std::span<const core::ColorComponentHueHint> powerless_hues){
        return editColorComponent(selected,channel,value,powerless_hues);},
      .begin_exposure=[this]{beginColorExposure();},.preview_exposure=[this](double stops){return previewColorExposure(stops);}});
  form_->addRow(QStringLiteral("Stroke color"),color_);
  // The secondary color is ordinary authored Stroke intent: the shared picker keys
  // it through its stroke address, and edits stage like the other brush settings.
  secondary_color_=new CompactAppearanceColorControl(QStringLiteral("BrushSecondary"),false,{
      .begin_sampling=[this]{finish();return beginGesture();},
      .preview=[this](core::Color color){core::AppearanceProperties patch;patch.brush_secondary_color=color;change(patch,true);},
      .commit=[this]{finish();},.cancel=[this]{cancel();}},form_->parentWidget(),factory_.brush_secondary_color);
  secondary_color_->configureAnimation(editor_,[this]{return addresses("brush_secondary_color");},[this]{refresh();notify();},callbacks_.failed);
  secondary_color_->setToolTip(QStringLiteral("Color that Secondary mix blends each dab toward"));
  gate(secondary_color_,"brush_secondary_color");
  form_->addRow(QStringLiteral("Secondary color"),secondary_color_);
  auto* compare=new QWidget(form_->parentWidget());auto* compare_row=row(compare);
  for(int i=0;i<2;++i) {
    auto* group=new QWidget(compare);auto* layout=new QVBoxLayout(group);layout->setContentsMargins(0,0,0,0);layout->setSpacing(3);
    layout->addWidget(new QLabel(i ? QStringLiteral("Colorized"):QStringLiteral("Original"),group));
    auto* preview=new BrushPreview(group);preview->setFixedHeight(84);layout->addWidget(preview);compare_row->addWidget(group,1);
     preview->setStrokeColorVisible(true);if(i)color_preview_=preview;else original_preview_=preview;
    if(!i)compare_row->addWidget(new QLabel(QStringLiteral("→"),compare));
  }
  form_->addRow(compare);heading("Color variation");columns("Amount");
  channel("Hue shift","brush_hue",-360,360,0,1,"°",core::kBrushHueChannel);
  channel("Saturation","brush_saturation",0,100,100,100," %",core::kBrushSaturationChannel);
  channel("Brightness","brush_brightness",0,100,100,100," %",core::kBrushBrightnessChannel);
  channel("Secondary mix","brush_secondary_mix",0,100,0,100," %",core::kBrushSecondaryMixChannel);
  mode<core::BrushVariationSampling>("Variation sampling","brush_variation_sampling");
  auto* random=new QWidget(form_->parentWidget());auto* layout=row(random);
  layout->addWidget(makeCheck(QStringLiteral("Randomize per stroke"),"brush_randomize_per_stroke",false,random));
  auto* reroll=new QPushButton(QStringLiteral("Reroll"),random);reroll->setIcon(ui_icon(u"rotate-cw"));layout->addWidget(reroll);
  gate(reroll,"brush_seed");
  connect(reroll,&QPushButton::clicked,this,[this]{setValue("brush_seed",std::fmod(draft_.brush_seed*1664525.+1013904223.,2147483648.),false);});
  layout->addWidget(makeCheck(QStringLiteral("Lock seed"),"brush_lock_seed",false,random));layout->addStretch();form_->addRow(random);
  number("Seed","brush_seed",0,2147483647,1)->setDecimals(0);
  auto* note=new QLabel(QStringLiteral("New strokes get their own variation. Existing strokes keep their appearance."),form_->parentWidget());
  note->setWordWrap(true);note->setStyleSheet(QStringLiteral("color:#989B92;font-size:11px;"));form_->addRow(note);
}

// Everything that decides how the stroke's paint lands, on one page: how dabs
// combine, how much they deposit, and what happens along the stroke's edges.
void BrushSettings::renderingControls() {
  mode<core::BrushRendering>("Rendering","brush_rendering");
  columns("Amount");
  channel("Opacity","opacity",0,100,100,100," %",core::kBrushOpacityChannel);
  channel("Flow","brush_flow",0,100,100,100," %",core::kBrushFlowChannel);
  heading("Wet Edges");
  auto* wet_edges=makeCheck(QStringLiteral("Wet edges"),"brush.wet.edges",false,form_->parentWidget());
  wet_edges->setToolTip(QStringLiteral("Gathers pigment along the edges of the whole stroke. Paint Layers only; not animated"));
  form_->addRow(wet_edges);
  number("Edge darkness","brush.wet.edge_darken",0,100,50,100," %")
      ->setToolTip(QStringLiteral("How much darker and denser the rim is than the stroke; the inside keeps its strength"));
  number("Edge width","brush.wet.edge_width",1,200,25,100," %")
      ->setToolTip(QStringLiteral("Size of the whole stain in brush widths: the soft bleed, the dark line and the fall-off behind it"));
  number("Pale center","brush.wet.edge_amount",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Thins the inside of the stroke and leaves the rim at full strength"));
  number("Edge variation","brush.wet.edge_variation",0,100,80,100," %")
      ->setToolTip(QStringLiteral("Makes the stain uneven: in broad patches, and where the stroke was fast or light, the dark line fades and the edge bleeds out wider"));
  number("Edge grain","brush.wet.edge_grain",0,100,50,100," %")
      ->setToolTip(QStringLiteral("Paper grain makes the edge wander and the dark line swell and thin"));
  heading("Burnt Edges");
  number("Burnt edges","brush_burnt_edges",0,100,0,100," %");
  mode<core::BrushBurntBlend>("Burnt edge blend","brush_burnt_edges_blend");
}

void BrushSettings::textureControls() {
  auto* toolbar=new QWidget(form_->parentWidget());auto* tools=row(toolbar);
  tools->addWidget(new QLabel(QStringLiteral("Texture layers"),toolbar),1);
  auto* add=new QPushButton(QStringLiteral("Add texture"),toolbar);add->setIcon(ui_icon(u"plus"));add->setObjectName(QStringLiteral("BrushAddTexture"));tools->addWidget(add);
  connect(add,&QPushButton::clicked,this,[this] {
    if(draft_.brush_behavior.get().textures.size()>=8){error(QStringLiteral("A brush can contain up to eight texture layers"));return;}
    core::BrushStructureEdit edit;edit.layer.id=core::make_uuid_v7();selected_texture_=draft_.brush_behavior.get().textures.size();
    core::AppearanceProperties patch;patch.brush_structure.push_back(std::move(edit));change(patch,false);
  });
  form_->addRow(toolbar);
  textures_=new QListWidget(form_->parentWidget());textures_->setObjectName(QStringLiteral("BrushTextureLayers"));
  textures_->setAccessibleName(QStringLiteral("Texture layers, applied in listed order"));textures_->setFixedHeight(174);
  textures_->setDragDropMode(QAbstractItemView::InternalMove);textures_->setDefaultDropAction(Qt::MoveAction);form_->addRow(textures_);
  texture_order_note_=new QLabel(QStringLiteral("On Paint Layers, Tip layers apply to each dab first; Along stroke and Canvas layers "
      "then apply in order over the built-up stroke."),form_->parentWidget());
  texture_order_note_->setObjectName(QStringLiteral("BrushTextureOrderNote"));texture_order_note_->setWordWrap(true);form_->addRow(texture_order_note_);
  connect(textures_,&QListWidget::currentRowChanged,this,[this](int index){if(loading_ || index<0)return;finish();selected_texture_=std::size_t(index);refresh();});
  connect(textures_->model(),&QAbstractItemModel::rowsMoved,this,[this](const QModelIndex&,int first,int,const QModelIndex&,int destination) {
    if(loading_)return;core::BrushStructureEdit edit;edit.action=core::BrushStructureAction::move;
    edit.index=std::size_t(first);edit.destination=std::size_t(destination>first ? destination-1:destination);
    selected_texture_=edit.destination;core::AppearanceProperties patch;patch.brush_structure.push_back(edit);change(patch,false);
  });
  texture_details_=new QWidget(form_->parentWidget());auto* details=new QVBoxLayout(texture_details_);details->setContentsMargins(0,0,0,0);
  texture_title_=new QLabel(texture_details_);texture_title_->setStyleSheet(QStringLiteral("font-size:16px;padding-top:8px;"));details->addWidget(texture_title_);
  auto* source=new QWidget(texture_details_);auto* source_row=row(source);source_row->addWidget(new QLabel(QStringLiteral("Source:"),source));
  texture_source_=new QLabel(source);texture_source_->setTextInteractionFlags(Qt::TextSelectableByMouse);source_row->addWidget(texture_source_,1);
  source_row->addWidget(libraryButton(source,true,QStringLiteral("Choose grain image from library"),
                                      QStringLiteral("BrushGrainImageLibrary"),
                                      [this](core::BrushTextureImage image) { applyTextureImage(std::move(image)); }));
  auto* replace=new QPushButton(QStringLiteral("Replace image…"),source);source_row->addWidget(replace);connect(replace,&QPushButton::clicked,this,[this]{replaceTexture();});details->addWidget(source);
  form_->addRow(texture_details_);
  mode<core::BrushTexture>("Procedural texture","texture.procedural");columns();
  parameter("Strength","texture.strength.value",0,100,65,100," %","texture.strength.");
  auto* deposition=makeCheck(QStringLiteral("Dry deposition"),"texture.deposition",false,form_->parentWidget());
  form_->addRow(deposition);deposition->setToolTip(QStringLiteral(
      "Strength controls how many grain peaks leave pigment. Map it to pressure for firm pencil or charcoal marks. "
      "On Canvas and Along stroke layers the stroke's coverage fills the grain it reaches, so firm strokes pack the grain."));
  number("Grain softness","texture.deposition_softness",0,100,0,100," %")->setToolTip(QStringLiteral(
      "Softens dry-grain edges and broadens tilted contact from dense to sparse coverage. Keeps solid pigment cores. "
      "On Canvas and Along stroke layers it sets how much of the grain fills as coverage builds up. Requires Dry deposition."));
  number("Height blend","texture.height",0,100,0,100," %")->setToolTip(QStringLiteral(
      "Treats the grain as a relief the paint must rise over, instead of a mask. Low flow and the soft rim of the tip "
      "leave opaque marks on the lowest grain only, like dry paint; full flow covers. Strength sets the depth of the relief. "
      "Paint Layers only, on Tip and Canvas mapping; canvas grain then also works with paint mixing."));
  parameter("Scale","texture.scale.value",1,10000,100,100," %","texture.scale.");
  parameter("Rotation","texture.rotation.value",-360000,360000,0,1,"°","texture.rotation.");
  mode<core::BrushMappingSpace>("Mapping","texture.space");
  // Movement drags Along stroke grain with the brush; Zoom applies to Along stroke and Tip grain.
  const auto space_limited=[this](ui::ScrubbableDoubleSpinBox* value,const char* field,bool tip,const char* tip_text) {
    value->setToolTip(QString::fromUtf8(tip_text));
    queueUpdate([this,value,field,tip] {
      if(selected_texture_>=draft_.brush_behavior.get().textures.size())return;
      const auto space=draft_.brush_behavior.get().textures[selected_texture_].space;
      value->setEnabled(fieldValue(draft_,field).has_value() &&
          (space==core::BrushMappingSpace::along_stroke || (tip && space==core::BrushMappingSpace::tip)));
    });
  };
  space_limited(number("Movement","texture.movement",0,100,100,100," %"),"texture.movement",false,
      "Along stroke grain: 100 % rolls with the stroke; lower values drag the grain with the brush into streaks.");
  space_limited(number("Zoom","texture.zoom",0,100,100,100," %"),"texture.zoom",true,
      "Along stroke and Tip grain: 100 % follows the brush size; 0 % keeps the paper's document size.");
  number("Offset jitter","texture.offset_jitter",0,100,0,100," %")->setToolTip(
      QStringLiteral("Shifts the grain by a random amount for each stroke, up to one full texture period."));
  number("Brightness","texture.brightness",-100,100,0,100," %")->setToolTip(QStringLiteral("Lightens or darkens the grain before blending."));
  number("Contrast","texture.contrast",-100,100,0,100," %")->setToolTip(QStringLiteral("Sharpens or flattens the grain around mid-gray before blending."));
  auto* flags=new QWidget(form_->parentWidget());auto* flag_row=row(flags);
  flag_row->addWidget(makeCheck(QStringLiteral("Invert"),"texture.invert",false,flags));
  flag_row->addWidget(makeCheck(QStringLiteral("Lock aspect ratio"),"texture.lock_aspect",true,flags));flag_row->addStretch();form_->addRow(flags);
  heading("Tip grain");mode<core::BrushTexture>("Grain style","brush_texture");number("Grain amount","brush_texture_amount",0,100,0,100," %");
}

QPixmap BrushSettings::textureThumbnail(const core::BrushTextureLayer& layer) {
  QImage image(36,36,QImage::Format_RGB32);
  for(int y=0;y<36;++y)for(int x=0;x<36;++x) {
    const int value=layer.image.pixels.empty() ? int(core::brush_random(1,std::size_t(y*36+x),std::size_t(layer.procedural))*210+30) :
        layer.image.pixels[std::size_t(y*layer.image.height/36)*layer.image.width+std::size_t(x*layer.image.width/36)];
    image.setPixel(x,y,qRgb(value,value,value));
  }
  return QPixmap::fromImage(image);
}

void BrushSettings::textureRow(QListWidgetItem* item,std::size_t index) {
  auto* widget=new QWidget(textures_);widget->setObjectName(QStringLiteral("BrushTextureRow"));auto* layout=row(widget,4);layout->setSpacing(8);
  const auto prefix="texture@"+std::to_string(index)+'.';
  auto* grip=new QLabel(widget);grip->setPixmap(ui_icon(u"grip-vertical").pixmap(14,20));
  grip->setAttribute(Qt::WA_TransparentForMouseEvents);layout->addWidget(grip);
  auto* visible=makeCheck(QStringLiteral("Layer visibility"),prefix+"enabled",true,widget);
  visible->setText({});visible->setIcon(ui_icon(u"eye"));visible->setFixedWidth(42);layout->addWidget(visible);
  auto* thumb=new QLabel(widget);thumb->setFixedSize(36,36);layout->addWidget(thumb);
  auto* name=new QLabel(widget);name->setAttribute(Qt::WA_TransparentForMouseEvents);layout->addWidget(name,1);
  auto* blend=makeMode<core::BrushMaskBlend>(QStringLiteral("Layer blend"),prefix+"blend",widget);blend->setFixedWidth(132);layout->addWidget(blend);
  auto* opacity=makeNumber(QStringLiteral("Layer opacity"),prefix+"opacity",0,100,100,100,QStringLiteral(" %"),widget);
  opacity->setFixedWidth(100);layout->addWidget(opacity);
  for(const auto& action:std::array<std::pair<const char*,const char16_t*>,2>{{{"Duplicate",u"copy"},{"Delete",u"trash-2"}}}) {
    auto* button=new QToolButton(widget);button->setIcon(ui_icon(QStringView(action.second)));button->setAccessibleName(QString::fromUtf8(action.first)+QStringLiteral(" texture layer"));
    button->setToolTip(button->accessibleName());layout->addWidget(button);
    connect(button,&QToolButton::clicked,this,[this,index,action=std::string(action.first)]{finish();selected_texture_=index;textureAction(action);});
  }
  queueUpdate([this,index,thumb,name,visible] {
    if(index>=draft_.brush_behavior.get().textures.size())return;const auto& layer=draft_.brush_behavior.get().textures[index];
    thumb->setPixmap(textureThumbnail(layer));name->setText(QString::fromStdString(layer.name));
    visible->setIcon(ui_icon(layer.enabled ? u"eye":u"eye-closed"));
  });
  item->setSizeHint({100,48});textures_->setItemWidget(item,widget);
}

void BrushSettings::refreshTextures() {
  if(!textures_)return;
  std::vector<core::Uuid> ids;for(const auto& layer:draft_.brush_behavior.get().textures)ids.push_back(layer.id);
  if(ids!=texture_ids_) {
    const QSignalBlocker block(textures_);texture_updates_.clear();textures_->clear();texture_ids_=ids;building_texture_rows_=true;
    for(std::size_t i=0;i<ids.size();++i) {
      auto* item=new QListWidgetItem(textures_);item->setData(Qt::UserRole,QString::fromStdString(ids[i].text()));textureRow(item,i);
    }
    building_texture_rows_=false;
  }
  selected_texture_=std::min(selected_texture_,ids.empty() ? std::size_t{0}:ids.size()-1);
  textures_->setFixedHeight(4+48*int(std::clamp(ids.size(),std::size_t{1},std::size_t{3})));
  const QSignalBlocker block(textures_);textures_->setCurrentRow(ids.empty() ? -1:int(selected_texture_));
  texture_details_->setVisible(!ids.empty());
  // Raster Tip grain is per dab and the other spaces mask the accumulated
  // stroke, so authored order holds across them only for Multiply.
  bool tip=false,stroke=false,reordered=false;
  for(const auto& layer:draft_.brush_behavior.get().textures) {
    if(!layer.enabled || !(layer.opacity>0))continue;
    const bool multiply=layer.blend==core::BrushMaskBlend::multiply;
    if(layer.space==core::BrushMappingSpace::tip){tip=true;reordered=reordered || (stroke && !multiply);}
    else{stroke=true;reordered=reordered || !multiply;}
  }
  texture_order_note_->setVisible(tip && stroke && reordered);
  if(!ids.empty()) {
    const auto& layer=draft_.brush_behavior.get().textures[selected_texture_];texture_title_->setText(QString::fromStdString(layer.name)+QStringLiteral(" · Layer settings"));
    texture_source_->setText(layer.image.pixels.empty() ? QStringLiteral("Procedural · ")+pretty(core::stroke_animation_mode_name(layer.procedural)):QString::fromStdString(layer.image.name));
  }
  if(secondary_) {const QSignalBlocker block_secondary(secondary_);secondary_->setCurrentText(QString::fromStdString(draft_.brush_behavior.get().secondary.name));}
}

void BrushSettings::textureAction(const std::string& action) {
  if(selected_texture_>=draft_.brush_behavior.get().textures.size())return;
  const auto& layers=draft_.brush_behavior.get().textures;core::BrushStructureEdit edit;edit.index=selected_texture_;
  if(action=="Duplicate") {
    if(layers.size()>=8){error(QStringLiteral("A brush can contain up to eight texture layers"));return;}
    edit.action=core::BrushStructureAction::duplicate;edit.layer.id=core::make_uuid_v7();++selected_texture_;
  } else if(action=="Delete")edit.action=core::BrushStructureAction::remove;
  else return;
  core::AppearanceProperties patch;patch.brush_structure.push_back(std::move(edit));change(patch,false);
}

std::optional<core::BrushTextureImage> BrushSettings::chooseBrushImage(const QString& title) {
  const auto path=run_file_browser(this,{.mode=FileBrowserMode::open,.title=title,.filters=QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp)")});
  if(path.isEmpty())return std::nullopt;
  QImageReader reader(path);reader.setAutoTransform(true);const auto size=reader.size();
  if(!size.isValid() || qint64(size.width())*size.height()>64000000){error(QStringLiteral("Choose an image up to 64 megapixels"));return std::nullopt;}
  const int limit=int(core::kBrushTextureImageLimit);
  if(size.width()>limit || size.height()>limit)reader.setScaledSize(size.scaled(limit,limit,Qt::KeepAspectRatio));auto image=reader.read();
  if(image.isNull()){error(reader.errorString());return std::nullopt;}
  if(image.width()>limit || image.height()>limit)image=image.scaled(limit,limit,Qt::KeepAspectRatio,Qt::SmoothTransformation);
  image=image.convertToFormat(QImage::Format_ARGB32);
  core::BrushTextureImage result;result.name=QFileInfo(path).fileName().left(240).toStdString();
  result.width=std::uint32_t(image.width());result.height=std::uint32_t(image.height());
  std::vector<std::uint8_t> pixels;pixels.reserve(std::size_t(image.width())*std::size_t(image.height()));
  for(int y=0;y<image.height();++y) {
    const auto* line=reinterpret_cast<const QRgb*>(image.constScanLine(y));
    for(int x=0;x<image.width();++x)pixels.push_back(std::uint8_t(qGray(line[x])*qAlpha(line[x])/255));
  }
  result.pixels=std::move(pixels);
  return result;
}

void BrushSettings::replaceTexture() {
  if(selected_texture_>=draft_.brush_behavior.get().textures.size())return;
  auto image=chooseBrushImage(QStringLiteral("Brush texture image"));
  if(!image)return;
  applyTextureImage(std::move(*image));
}

void BrushSettings::applyTextureImage(core::BrushTextureImage image) {
  if (selected_texture_ >= draft_.brush_behavior.get().textures.size()) return;
  core::BrushStructureEdit edit;
  edit.action = core::BrushStructureAction::image;
  edit.index = selected_texture_;
  // An imported file is named after the file; a library image already has a display name.
  edit.layer.name = QFileInfo(QString::fromStdString(image.name)).completeBaseName().left(240).toStdString();
  edit.layer.image = std::move(image);
  core::AppearanceProperties patch;
  patch.brush_structure.push_back(std::move(edit));
  change(patch, false);
}

QPushButton* BrushSettings::libraryButton(QWidget* parent, bool grains, const QString& accessible_name,
                                          const QString& help, std::function<void(core::BrushTextureImage)> use) {
  auto* button = new QPushButton(QStringLiteral("Library…"), parent);
  button->setAccessibleName(accessible_name);
  bind_attribute_help(button, help);
  connect(button, &QPushButton::clicked, this, [this, button, grains, use = std::move(use)] {
    if (!image_picker_) image_picker_ = new BrushImagePicker(this);
    image_picker_->open(*button, grains, use);
  });
  return button;
}

void BrushSettings::tipImageControls() {
  // A bitmap tip (white = paint); importing one also
  // selects the Image tip shape. The image itself is a structural, unkeyed edit.
  auto* source=new QWidget(form_->parentWidget());auto* layout=row(source);layout->setSpacing(8);
  auto* thumb=new QLabel(source);thumb->setFixedSize(36,36);thumb->setObjectName(QStringLiteral("BrushTipImageThumbnail"));layout->addWidget(thumb);
  auto* name=new QLabel(source);name->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(name,1);
  auto* import=new QPushButton(QStringLiteral("Import…"),source);import->setAccessibleName(QStringLiteral("Import tip image"));
  import->setToolTip(QStringLiteral("Use a grayscale image as the brush tip: white paints, black and transparent areas stay clear"));
  // A library image and an imported file become the tip the same way.
  const auto use_tip = [this](core::BrushTextureImage image) {
    finish();
    core::BrushStructureEdit edit;
    edit.action = core::BrushStructureAction::tip_image;
    edit.layer.image = std::move(image);
    core::AppearanceProperties patch;
    patch.brush_structure.push_back(std::move(edit));
    patch.brush_tip = core::BrushTip::image;
    change(patch, false);
  };
  layout->addWidget(libraryButton(source, false, QStringLiteral("Choose tip image from library"),
                                  QStringLiteral("BrushTipImageLibrary"), use_tip));
  layout->addWidget(import);form_->addRow(QStringLiteral("Tip image"),source);
  connect(import, &QPushButton::clicked, this, [this, use_tip] {
    if (auto image = chooseBrushImage(QStringLiteral("Brush tip image"))) use_tip(std::move(*image));
  });
  queueUpdate([this,thumb,name] {
    const auto& image=draft_.brush_behavior.get().tip_image;
    name->setText(image.pixels.empty() ? QStringLiteral("None"):QString::fromStdString(image.name));
    QImage preview(36,36,QImage::Format_RGB32);preview.fill(Qt::black);
    if(!image.pixels.empty()) {
      const auto side=std::max(image.width,image.height);
      for(int y=0;y<36;++y)for(int x=0;x<36;++x) {
        const auto sx=std::uint32_t(x)*side/36,sy=std::uint32_t(y)*side/36;
        const int value=sx<image.width && sy<image.height ? image.pixels[std::size_t(sy)*image.width+sx]:0;
        preview.setPixel(x,y,qRgb(value,value,value));
      }
    }
    thumb->setPixmap(QPixmap::fromImage(preview));
  });
}

void BrushSettings::endTileControls() {
  // Pattern brushes can end in fixed start/end artwork taken from a library preset,
  // like the Dual Brush secondary tip; the repeating middle tile is unchanged.
  const auto presets=callbacks_.presets ? callbacks_.presets():core::builtin_brush_presets();
  std::vector<std::size_t> sources;
  for(std::size_t i=0;i<presets.size();++i)
    if(std::ranges::any_of(presets[i].stroke.brush_art,[](const auto& shape){return shape.part==core::BrushTilePart::middle;}))sources.push_back(i);
  for(const auto part:{core::BrushTilePart::start,core::BrushTilePart::end}) {
    const auto label=part==core::BrushTilePart::start ? QStringLiteral("Start tile"):QStringLiteral("End tile");
    auto* choice=new QComboBox(form_->parentWidget());choice->setAccessibleName(label);
    choice->setObjectName(part==core::BrushTilePart::start ? QStringLiteral("BrushStartTile"):QStringLiteral("BrushEndTile"));
    choice->addItem(QStringLiteral("None"));
    std::vector<core::AppearanceEntry> strokes;
    for(const auto index:sources){choice->addItem(QString::fromStdString(presets[index].name));strokes.push_back(presets[index].stroke);}
    BrushThumbnailStore::shared().request(std::move(strokes),BrushThumbnailSize::selector,devicePixelRatioF(),choice,
        [choice](std::size_t index,const QPixmap& thumbnail){choice->setItemIcon(int(index)+1,ui_preview_icon(thumbnail));});
    choice->setPlaceholderText(QStringLiteral("Custom artwork"));
    form_->addRow(label,choice);
    connect(choice,qOverload<int>(&QComboBox::activated),this,[this,part,sources,presets](int index) {
      if(index<0)return;
      auto art=draft_.brush_art;
      std::erase_if(art,[part](const auto& shape){return shape.part==part;});
      if(index>0)for(auto shape:presets[sources[std::size_t(index-1)]].stroke.brush_art)
        if(shape.part==core::BrushTilePart::middle){shape.part=part;art.push_back(std::move(shape));}
      if(!core::valid_brush_art(art)){error(QStringLiteral("Tile artwork exceeds the brush artwork limit"));refresh();return;}
      core::AppearanceProperties patch;patch.brush_art=std::move(art);change(patch,false);
    });
    auto* choice_label=form_->labelForField(choice);
    updates_.push_back([this,choice,choice_label,part]{
      const bool visible=draft_.brush_family==core::BrushFamily::pattern;
      choice->setVisible(visible);choice_label->setVisible(visible);
      const QSignalBlocker block(choice);
      const bool has=std::ranges::any_of(draft_.brush_art,[part](const auto& shape){return shape.part==part;});
      choice->setCurrentIndex(has ? -1:0);
    });
  }
}

void BrushSettings::dualControls() {
  check("Enable Dual Brush","brush_dual_enabled",false);
  auto* explanation=new QLabel(QStringLiteral("The secondary brush masks the primary stroke. Its captured tip stays with the preset."),form_->parentWidget());
  explanation->setWordWrap(true);explanation->setStyleSheet(QStringLiteral("color:#AAAAA2;padding-bottom:10px;"));form_->addRow(explanation);
  secondary_=new QComboBox(form_->parentWidget());secondary_->setObjectName(QStringLiteral("BrushSecondaryPreset"));secondary_->setAccessibleName(QStringLiteral("Secondary brush"));
  const auto presets=callbacks_.presets ? callbacks_.presets():core::builtin_brush_presets();
  std::vector<core::AppearanceEntry> strokes;
  for(const auto& preset:presets){secondary_->addItem(QString::fromStdString(preset.name));strokes.push_back(preset.stroke);}
  BrushThumbnailStore::shared().request(std::move(strokes),BrushThumbnailSize::selector,devicePixelRatioF(),secondary_,
      [combo=secondary_](std::size_t index,const QPixmap& thumbnail){combo->setItemIcon(int(index),ui_preview_icon(thumbnail));});
  form_->addRow(QStringLiteral("Secondary brush"),secondary_);
  connect(secondary_,qOverload<int>(&QComboBox::activated),this,[this](int index) {
    const auto presets=callbacks_.presets ? callbacks_.presets():core::builtin_brush_presets();
    if(index<0 || std::size_t(index)>=presets.size())return;
    const auto& preset=presets[std::size_t(index)];core::BrushStructureEdit edit;edit.action=core::BrushStructureAction::secondary;
    edit.secondary={preset.name,preset.stroke.brush_tip,preset.stroke.brush_texture,preset.stroke.brush_texture_amount,
        preset.stroke.brush_flattening,preset.stroke.brush_angle,preset.stroke.brush_art,
        preset.stroke.brush_tip==core::BrushTip::image ? preset.stroke.brush_behavior.get().tip_image:core::BrushTextureImage{}};
    core::AppearanceProperties patch;patch.brush_structure.push_back(std::move(edit));change(patch,false);
  });
  mode<core::BrushMaskBlend>("Blend","brush_dual_blend");
  number("Size","brush_dual_size",1,1000,50,100," %");
  number("Spacing","brush_dual_spacing",1,1000,50,100," %");
  number("Scatter","brush_dual_scatter",0,1000,0,100," %");
  number("Strength","brush_dual_strength",0,100,100,100," %");
  heading("Secondary dynamics");
  number("Angle","brush_dual_angle",-360,360,0,1,"°");
  number("Size jitter","brush_dual_size_jitter",0,100,0,100," %");
  number("Angle jitter","brush_dual_angle_jitter",0,180,0,1,"°");
  number("Opacity jitter","brush_dual_opacity_jitter",0,100,0,100," %");
  dualGrainControls();
}

void BrushSettings::dualGrainControls() {
  // The secondary tip's own grain: one texture layer masking the secondary stream.
  heading("Secondary grain");
  check("Grain","brush.dual.texture.enabled",false);
  mode<core::BrushTexture>("Procedural texture","brush.dual.texture.procedural");
  auto* source=new QWidget(form_->parentWidget());auto* layout=row(source);layout->setSpacing(8);
  auto* name=new QLabel(source);name->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(name,1);
  auto* import=new QPushButton(QStringLiteral("Import…"),source);import->setAccessibleName(QStringLiteral("Import secondary grain image"));
  import->setToolTip(QStringLiteral("Use a grayscale image as the secondary grain instead of the procedural texture"));
  auto* clear=new QPushButton(QStringLiteral("Clear"),source);clear->setAccessibleName(QStringLiteral("Clear secondary grain image"));
  auto* library_slot=new QHBoxLayout;layout->addLayout(library_slot);
  layout->addWidget(import);layout->addWidget(clear);form_->addRow(QStringLiteral("Grain image"),source);
  const auto replace=[this](core::BrushTextureImage image) {
    finish();
    core::BrushStructureEdit edit;edit.action=core::BrushStructureAction::dual_image;
    edit.layer.name=image.pixels.empty() ? core::BrushTextureLayer{}.name:image.name;edit.layer.image=std::move(image);
    core::AppearanceProperties patch;patch.brush_structure.push_back(std::move(edit));change(patch,false);
  };
  connect(import,&QPushButton::clicked,this,[this,replace] {
    if(auto image=chooseBrushImage(QStringLiteral("Secondary grain image")))replace(std::move(*image));
  });
  connect(clear,&QPushButton::clicked,this,[replace]{replace({});});
  library_slot->addWidget(libraryButton(source, true, QStringLiteral("Choose secondary grain image from library"),
                                        QStringLiteral("BrushSecondaryGrainImageLibrary"), replace));
  queueUpdate([this,name,clear] {
    const auto& image=draft_.brush_behavior.get().dual_texture.image;
    name->setText(image.pixels.empty() ? QStringLiteral("Procedural"):QString::fromStdString(image.name));
    clear->setEnabled(!image.pixels.empty());
  });
  mode<core::BrushMaskBlend>("Grain blend","brush.dual.texture.blend");
  number("Grain opacity","brush.dual.texture.opacity",0,100,100,100," %");
  parameter("Grain strength","brush.dual.texture.strength.value",0,100,65,100," %","brush.dual.texture.strength.");
  auto* deposition=makeCheck(QStringLiteral("Dry deposition"),"brush.dual.texture.deposition",false,form_->parentWidget());
  form_->addRow(deposition);deposition->setToolTip(QStringLiteral(
      "Grain strength controls deposit coverage instead of transparency."));
  number("Grain softness","brush.dual.texture.deposition_softness",0,100,0,100," %")->setToolTip(QStringLiteral(
      "Smooths individual dry-grain edges while keeping solid pigment cores. Requires Dry deposition."));
  parameter("Grain scale","brush.dual.texture.scale.value",1,10000,100,100," %","brush.dual.texture.scale.");
  parameter("Grain rotation","brush.dual.texture.rotation.value",-360000,360000,0,1,"°","brush.dual.texture.rotation.");
  mode<core::BrushMappingSpace>("Grain mapping","brush.dual.texture.space");
  number("Grain movement","brush.dual.texture.movement",0,100,100,100," %");
  number("Grain zoom","brush.dual.texture.zoom",0,100,100,100," %");
  number("Grain offset jitter","brush.dual.texture.offset_jitter",0,100,0,100," %");
  number("Grain brightness","brush.dual.texture.brightness",-100,100,0,100," %");
  number("Grain contrast","brush.dual.texture.contrast",-100,100,0,100," %");
  auto* flags=new QWidget(form_->parentWidget());auto* flag_row=row(flags);
  flag_row->addWidget(makeCheck(QStringLiteral("Invert grain"),"brush.dual.texture.invert",false,flags));
  flag_row->addWidget(makeCheck(QStringLiteral("Lock aspect ratio"),"brush.dual.texture.lock_aspect",true,flags));
  flag_row->addStretch();form_->addRow(flags);
}

void BrushSettings::wetControls() {
  auto* explanation=new QLabel(QStringLiteral("Paint Layers only. These settings travel with the preset and are not animated; vector strokes ignore them."),form_->parentWidget());
  explanation->setWordWrap(true);explanation->setStyleSheet(QStringLiteral("color:#AAAAA2;padding-bottom:10px;"));form_->addRow(explanation);
  heading("Paint Mixing");
  check("Mix with canvas paint","brush.wet.mixing",false);
  mode<core::BrushMixCarry>("Carry","brush.wet.carry")
      ->setToolTip(QStringLiteral("Smear carries an image of the picked-up paint, so it streaks; Dull carries one blended color"));
  number("Wet","brush.wet.wet",0,100,50,100," %")
      ->setToolTip(QStringLiteral("How much canvas paint the brush picks up per brush width"));
  number("Load","brush.wet.load",0,100,80,100," %")
      ->setToolTip(QStringLiteral("Share of fresh paint in what the brush lays down; 0% only moves canvas paint"));
  number("Dry out","brush.wet.dry_out",0,100,0,100," %")
      ->setToolTip(QStringLiteral("How fast the fresh paint runs out, per brush width of travel"));
  number("Pressure mix","brush.wet.pressure_mix",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Light pressure lays down fresh paint and firm pressure mixes in picked-up paint"));
  number("Wetness jitter","brush.wet.wetness_jitter",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Randomly lowers Wet for each dab"));
  number("Mix blur","brush.wet.blur",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Softens the picked-up paint the brush lays down; 100% blurs by a quarter of the brush width. Smear only"));
  number("Blur jitter","brush.wet.blur_jitter",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Randomly lowers Mix blur for each dab"));
  number("Mix softening","brush.wet.softening",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Blends the picked-up paint toward its average color, so streaks fade. Smear only"));
}

void BrushSettings::penControls() {
  heading("Tilt");
  number("Tilt cut-off","brush_tilt_cutoff",0,90,0,1,"°")
      ->setToolTip(QStringLiteral("Tilt inputs only respond once the pen leans lower than this angle above the canvas; 0° uses the full range"));
  number("Tilt size compression","brush_tilt_size_compression",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Tilting the pen flat shrinks the tip by up to this amount, whatever input drives Size"));
  number("Tilt shading","brush_tilt_shading",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Tilting keeps the contact side dense and opens softer, larger gaps toward the lifted side. "
                                   "Without a texture in Tip space, the tip keeps a firm edge under the pen and leaves fewer marks toward the lean"));
  auto* explanation=new QLabel(QStringLiteral("Input processing for Pencil and Paint Layer strokes. Saved with the preset and not animated; the processed input becomes the stroke."),form_->parentWidget());
  explanation->setWordWrap(true);explanation->setStyleSheet(QStringLiteral("color:#AAAAA2;padding:10px 0;"));form_->addRow(explanation);
  heading("Stabilization");
  number("StreamLine","brush.pen.streamline",0,100,0,100," %")
      ->setToolTip(QStringLiteral("The line trails behind the pen and smooths out wobbles; higher values lag more"));
  number("Stabilization","brush.pen.stabilization",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Averages the last moments of pen movement; higher values average over a longer time"));
  heading("Pressure");
  number("Pressure smoothing","brush.pen.pressure_smoothing",0,100,0,100," %")
      ->setToolTip(QStringLiteral("Evens out sudden pressure changes"));
  number("Pressure response","brush.pen.pressure_response",-100,100,0,100," %")
      ->setToolTip(QStringLiteral("Positive values give more paint at light pressure, negative values need a firmer touch"));
  heading("Hover Preview");
  check("Fill tip with paint color","brush.pen.hover_fill",false);
  number("Hover pressure","brush.pen.hover_pressure",0,100,100,100," %")
      ->setToolTip(QStringLiteral("The Paint Layer cursor previews the tip at this pressure"));
}

}  // namespace vecto::ui::windows
