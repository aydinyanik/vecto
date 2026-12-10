#include "stroke_settings_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

void StrokeSettingsControls::populateGradientModes(QComboBox& combo) {
  combo.addItem(QStringLiteral("Linear"), static_cast<int>(core::PathGradientMode::linear));
  combo.addItem(QStringLiteral("Along Curve"), static_cast<int>(core::PathGradientMode::along_curve));
  combo.addItem(QStringLiteral("Index"), static_cast<int>(core::PathGradientMode::index));
  combo.addItem(QStringLiteral("Radial"), static_cast<int>(core::PathGradientMode::radial));
  combo.addItem(QStringLiteral("Conic"), static_cast<int>(core::PathGradientMode::conic));
  combo.addItem(QStringLiteral("Diamond"), static_cast<int>(core::PathGradientMode::diamond));
  combo.addItem(QStringLiteral("Noise"), static_cast<int>(core::PathGradientMode::noise));
}

StrokeSettingsControls::StrokeSettingsControls(Callbacks callbacks, QWidget* parent)
  : QWidget(parent), callbacks_(std::move(callbacks)) {
  auto* contents = new QVBoxLayout(this);
  contents->setContentsMargins(0, 4, 0, 4); contents->setSpacing(8);
  contents->setAlignment(Qt::AlignTop);
  setMinimumWidth(520);
  const auto form = [](QWidget* parent) {
    auto* result = new QGridLayout(parent);
    result->setContentsMargins(0, 0, 0, 0); result->setSpacing(8);
    result->setColumnMinimumWidth(0, 80); result->setColumnStretch(1, 1);
    return result;
  };
  const auto section = [this, contents, form](const QString& title, bool expanded) {
    auto* body = new QWidget(this);
    auto* grid = form(body);
    auto* group = new CollapsibleAttributeSection(title, body, this);
    group->setExpanded(expanded); contents->addWidget(group);
    return grid;
  };
  type_ = combo({"Solid", "Gradient"});
  type_->setAccessibleName(QStringLiteral("Stroke material type"));
  mode_ = new QComboBox(this);
  populateGradientModes(*mode_);
  mode_->setObjectName(QStringLiteral("StrokeGradientMode"));
  mode_->setAccessibleName(QStringLiteral("Stroke gradient mode"));
  color_ = new CompactAppearanceColorControl(
      QStringLiteral("Stroke"), true, callbacks_.color, this, core::StrokeIntent{}.color);
  color_->setObjectName(QStringLiteral("StrokePopoverColorSampler"));
  alignment_ = combo({"Inside", "Center", "Outside"});
  width_ = number(0.0, 10000.0, 3.0);
  miter_ = number(1.0, 1000.0, 4.0);
  cap_ = combo({"Butt", "Round", "Square"});
  join_ = combo({"Miter", "Round", "Bevel"});
  const core::AppearanceEntry defaults;
  bind_combo_default(type_, 0);
  bind_combo_default(mode_, 0);
  bind_combo_default(alignment_, static_cast<int>(defaults.stroke_alignment));
  bind_combo_default(cap_, static_cast<int>(defaults.stroke_cap));
  bind_combo_default(join_, static_cast<int>(defaults.stroke_join));
  fit_endpoints_ = new MixedStateCheckBox({}, this, defaults.stroke_fit_endpoints);
  fit_endpoints_->setObjectName(QStringLiteral("StrokeFitEndpointsField"));
  fit_endpoints_->setAccessibleName(QStringLiteral("Fit caps to endpoints"));
  fit_endpoints_->setToolTip(QStringLiteral("Pull rounded and square caps inward so their tips end at the open path endpoints"));
  dash_offset_ = number(-10000.0, 10000.0, 0.0);
  pressure_influence_ = number(0.0, 1.0, defaults.stroke_pressure_influence);
  pressure_influence_->setSingleStep(0.05);
  pressure_influence_->setToolTip(QStringLiteral("Recorded pressure influence: 0 is off, 1 is full pressure"));
  use_brush_ = new MixedStateCheckBox({}, this, defaults.brush_enabled);
  use_brush_->setObjectName(QStringLiteral("StrokeUseBrushField"));
  use_brush_->setAccessibleName(QStringLiteral("Use Brush"));
  use_brush_->setToolTip(QStringLiteral("Enable the applied brush; choose a brush in the Brushes panel first"));
  remove_brush_ = new QPushButton(QStringLiteral("Remove Brush"), this);
  remove_brush_->setObjectName(QStringLiteral("RemoveStrokeBrushButton"));
  remove_brush_->setToolTip(QStringLiteral("Return to an ordinary Stroke with pressure influence off; keep the curve and recorded pressure"));
  dash_group_ = new QWidget(this);
  dash_group_->setObjectName(QStringLiteral("StrokeDashPatternGroup"));
  dash_group_->setFixedHeight(34);
  dash_group_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  dash_layout_ = new QHBoxLayout(dash_group_);
  dash_layout_->setContentsMargins(0, 0, 0, 0); dash_layout_->setSpacing(1);
  remove_dash_ = new QPushButton(QStringLiteral("−"), this);
  add_dash_ = new QPushButton(QStringLiteral("+"), this);
  remove_dash_->setObjectName(QStringLiteral("StrokeDashPatternRemove"));
  add_dash_->setObjectName(QStringLiteral("StrokeDashPatternAdd"));
  for (auto* button : {remove_dash_, add_dash_}) button->setFixedSize(34, 34);
  remove_dash_->setAccessibleName(QStringLiteral("Remove last dash pattern value"));
  add_dash_->setAccessibleName(QStringLiteral("Add dash pattern value"));
  reset_width_ = new QPushButton(ui_icon(u"rotate-cw"), {}, this);
  reset_width_->setFixedSize(34, 34);
  reset_width_->setToolTip(QStringLiteral("Reset width profile"));
  reset_width_->setObjectName(QStringLiteral("ResetStrokeWidthProfileButton"));
  reset_width_->setAccessibleName(QStringLiteral("Reset variable-width profile"));
  expand_ = new QPushButton(QStringLiteral("Expand stroke"), this);
  expand_->setObjectName(QStringLiteral("ExpandStrokeButton"));

  alignment_->setObjectName(QStringLiteral("StrokeAlignmentField"));
  width_->setObjectName(QStringLiteral("StrokeWidthField"));
  miter_->setObjectName(QStringLiteral("StrokeMiterField"));
  cap_->setObjectName(QStringLiteral("StrokeCapField"));
  join_->setObjectName(QStringLiteral("StrokeJoinField"));
  dash_offset_->setObjectName(QStringLiteral("StrokeDashOffsetField"));
  pressure_influence_->setObjectName(QStringLiteral("StrokePressureInfluenceField"));
  alignment_->setAccessibleName(QStringLiteral("Stroke alignment"));
  width_->setAccessibleName(QStringLiteral("Stroke width"));
  miter_->setAccessibleName(QStringLiteral("Stroke miter limit"));
  cap_->setAccessibleName(QStringLiteral("Stroke cap"));
  join_->setAccessibleName(QStringLiteral("Stroke join"));
  dash_offset_->setAccessibleName(QStringLiteral("Stroke dash offset"));
  pressure_influence_->setAccessibleName(QStringLiteral("Pencil pressure influence"));

  material_form_ = section(QStringLiteral("Color"), true);
  type_label_=new QLabel(QStringLiteral("Type"),this);
  material_form_->addWidget(type_label_,0,0);
  material_form_->addWidget(type_, 0, 1);
  color_label_ = new QLabel(QStringLiteral("Color"), this);
  material_form_->addWidget(color_label_, 1, 0);
  material_form_->addWidget(color_, 1, 1);

  auto* gradient = new QWidget(this);
  gradient_form_ = form(gradient);
  gradient_section_ = new CollapsibleAttributeSection(QStringLiteral("Gradient"), gradient, this);
  contents->addWidget(gradient_section_);
  mode_label_ = new QLabel(QStringLiteral("Mode"), this);
  gradient_form_->addWidget(mode_label_, 0, 0);
  gradient_form_->addWidget(mode_, 0, 1);
  path_length_ = new PathLengthGradientControls(callbacks_.path_length, this);
  gradient_form_->addWidget(path_length_, 1, 0, 1, 2);

  contents->addWidget(new AttributeSectionDivider(this));
  auto* shape = new QWidget(this);
  stroke_form_ = form(shape); stroke_form_->setColumnStretch(3, 1);
  stroke_form_->setColumnMinimumWidth(2, 80);
  stroke_form_->addWidget(new QLabel(QStringLiteral("Width"), this), 0, 0);
  stroke_form_->addWidget(width_, 0, 1);
  stroke_form_->addWidget(new QLabel(QStringLiteral("Alignment"), this), 0, 2);
  stroke_form_->addWidget(alignment_, 0, 3);
  stroke_form_->addWidget(new QLabel(QStringLiteral("Cap"), this), 1, 0);
  stroke_form_->addWidget(cap_, 1, 1);
  stroke_form_->addWidget(new QLabel(QStringLiteral("Join"), this), 1, 2);
  stroke_form_->addWidget(join_, 1, 3);
  auto* endpoints = new QWidget(this);
  endpoints_form_ = new QGridLayout(endpoints);
  endpoints_form_->setContentsMargins(0, 0, 0, 0); endpoints_form_->setSpacing(8);
  endpoints_form_->addWidget(fit_endpoints_, 0, 0);
  endpoints_form_->addWidget(new QLabel(QStringLiteral("Fit caps to endpoints"), this), 0, 1);
  endpoints_form_->setColumnStretch(1, 1);
  stroke_form_->addWidget(endpoints, 2, 0, 1, 2);
  stroke_form_->addWidget(new QLabel(QStringLiteral("Miter limit"), this), 2, 2);
  stroke_form_->addWidget(miter_, 2, 3);
  contents->addWidget(shape);

  dashes_form_ = section(QStringLiteral("Dashes"), false);
  dashes_form_->addWidget(new QLabel(QStringLiteral("Pattern"), this), 0, 0);
  dashes_form_->addWidget(dash_group_, 0, 1);
  dashes_form_->addWidget(remove_dash_, 0, 2); dashes_form_->addWidget(add_dash_, 0, 3);
  dashes_form_->addWidget(new QLabel(QStringLiteral("Dash offset"), this), 1, 0);
  dashes_form_->addWidget(dash_offset_, 1, 1);

  profile_form_ = section(QStringLiteral("Width profile"), false);
  profile_label_ = new QLabel(QStringLiteral("Uniform"), this);
  profile_form_->addWidget(new QLabel(QStringLiteral("Profile"), this), 0, 0);
  profile_form_->addWidget(profile_label_, 0, 1);
  profile_form_->addWidget(reset_width_, 0, 2);
  profile_form_->addWidget(new QLabel(QStringLiteral("Pressure"), this), 1, 0);
  profile_form_->addWidget(pressure_influence_, 1, 1, 1, 2);

  brush_form_ = section(QStringLiteral("Brush"), false);
  brush_form_->addWidget(new QLabel(QStringLiteral("Use Brush"), this), 0, 0);
  brush_form_->addWidget(use_brush_, 0, 1);
  brush_form_->addWidget(remove_brush_, 0, 2);
  contents->addWidget(new AttributeSectionDivider(this));
  contents->addWidget(expand_);

  connect(use_brush_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (state == Qt::PartiallyChecked) return;
    core::AppearanceProperties properties; properties.brush_enabled = state == Qt::Checked;
    emit_change(properties);
  });
  connect(fit_endpoints_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (state == Qt::PartiallyChecked) return;
    core::AppearanceProperties properties; properties.stroke_fit_endpoints = state == Qt::Checked;
    emit_change(properties);
  });
  connect(remove_brush_, &QPushButton::clicked, this, [this] {
    core::AppearanceProperties properties;
    properties.brush_enabled = false; properties.brush_family = core::BrushFamily::none;
    properties.stroke_pressure_influence = 0.0;
    emit_change(properties);
  });

  connect(type_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (refreshing_) return;
    if (callbacks_.set_gradient_enabled) callbacks_.set_gradient_enabled(value == 1);
  });
  connect(mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (!refreshing_ && callbacks_.set_gradient_mode)
      callbacks_.set_gradient_mode(static_cast<core::PathGradientMode>(value));
  });
  connect(width_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    core::AppearanceProperties properties; properties.stroke_width = value;
    emit_stream(properties);
  });
  connect(miter_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    core::AppearanceProperties properties; properties.miter_limit = value;
    emit_stream(properties);
  });
  connect(dash_offset_, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
          [this](double value) {
    core::AppearanceProperties properties; properties.dash_offset = value;
    emit_stream(properties);
  });
  connect(pressure_influence_, qOverload<double>(&QDoubleSpinBox::valueChanged),
          this, [this](double value) {
    core::AppearanceProperties properties;
    properties.stroke_pressure_influence = value;
    emit_stream(properties);
  });
  connect(alignment_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if(value<0) return;
    core::AppearanceProperties properties;
    properties.stroke_alignment = static_cast<core::StrokeAlignment>(value);
    emit_change(properties);
  });
  connect(cap_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if(value<0) return;
    core::AppearanceProperties properties;
    properties.stroke_cap = static_cast<core::StrokeCap>(value); emit_change(properties);
  });
  connect(join_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if(value<0) return;
    core::AppearanceProperties properties;
    properties.stroke_join = static_cast<core::StrokeJoin>(value); emit_change(properties);
    miter_->setVisible(value == 0);
  });
  configure_gesture_field(width_); configure_gesture_field(miter_);
  configure_gesture_field(dash_offset_); configure_gesture_field(pressure_influence_);
  connect(add_dash_, &QPushButton::clicked, this, [this] {
    QTimer::singleShot(0, this, [this] {
      core::AppearanceProperties properties; properties.dash_count_delta=1; emit_change(properties);
    });
  });
  connect(reset_width_, &QPushButton::clicked, this, [this] {
    core::AppearanceProperties properties;
    properties.stroke_width_profile = std::vector<core::StrokeWidthKnot>{};
    emit_change(properties);
  });
  connect(expand_, &QPushButton::clicked, this, [this] {
    if (!callbacks_.expand_stroke) return;
    QTimer::singleShot(0, this, [this] {
      if (callbacks_.expand_stroke) callbacks_.expand_stroke();
    });
  });
  connect(remove_dash_, &QPushButton::clicked, this, [this] {
    QTimer::singleShot(0, this, [this] {
      core::AppearanceProperties properties; properties.dash_count_delta=-1; emit_change(properties);
    });
  });
}

CompactAppearanceColorControl* StrokeSettingsControls::solidColorControl() const { return color_; }

void StrokeSettingsControls::configureStrokeAnimation(core::EditorServices& editor,PathLengthGradientControls::MaterialAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed) {
  struct Row {QWidget* input; const char* field; QGridLayout* form; int row; int column{};};
  const std::array<Row,9> rows{{{width_,"stroke_width",stroke_form_,0},
      {miter_,"miter_limit",stroke_form_,2,2},{dash_offset_,"dash_offset",dashes_form_,1},
      {pressure_influence_,"stroke_pressure_influence",profile_form_,1,0},
      {alignment_,"stroke_alignment",stroke_form_,0,2},{cap_,"stroke_cap",stroke_form_,1},
      {join_,"stroke_join",stroke_form_,1,2},{use_brush_,"brush_enabled",brush_form_,0},
      {fit_endpoints_,"stroke_fit_endpoints",endpoints_form_,0,1}}};
  for(const auto& row:rows) {
    auto* old=qobject_cast<QLabel*>(row.form->itemAtPosition(row.row,row.column)->widget());
    const auto caption=old->text(); row.form->removeWidget(old); delete old;
    const std::string field=row.field;
    row.form->addWidget(material_controls_.label(editor,row.input,caption,
        {.animatable=true,.addresses=[addresses,field]{return addresses(field);}},changed,failed,this),row.row,row.column);
  }
  stroke_refresh_=[this,&editor,addresses,rows] {
    for(const auto& row:rows) {
      const auto targets=addresses(row.field);
      if(auto* input=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(row.input))
        show_component_numeric_mixed(*input,editor.session.displayed_document(),targets);
      else {
        std::optional<core::AnimationValue> first; bool mixed{};
        for(const auto& target:targets) if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
          if(first && *first!=*value) mixed=true;
          if(!first) first=value;
        }
        if(auto* combo=qobject_cast<QComboBox*>(row.input)) {
          combo->setProperty("vectoMixed",mixed);
          if(mixed) {combo->setPlaceholderText(QStringLiteral("—")); combo->setCurrentIndex(-1);}
        } else if(auto* check=qobject_cast<QCheckBox*>(row.input)) {
          const QSignalBlocker block(check);
          check->setCheckState(mixed ? Qt::PartiallyChecked : first && std::get<bool>(*first) ? Qt::Checked : Qt::Unchecked);
        }
      }
    }
    miter_->setVisible(std::ranges::any_of(addresses("stroke_join"), [&](const auto& target) {
      const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property);
      return value && std::get<std::string>(*value)=="miter";
    }));
    bool assigned{};
    for(const auto& target:addresses("brush_family"))
      if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property))
        assigned |= std::get<std::string>(*value)!="none";
    use_brush_->setEnabled(assigned); remove_brush_->setEnabled(assigned);
    material_controls_.refresh();
  };
}

void StrokeSettingsControls::configureWidthAnimation(core::EditorServices& editor,
    std::function<std::vector<core::AppearanceEntrySelection>()> selections,
    std::function<void()> changed,std::function<void(QString)> failed) {
  configureDashAnimation(editor,selections,changed,failed);
  profile_label_->setFocusPolicy(Qt::StrongFocus);
  profile_label_->setAccessibleName(QStringLiteral("Stroke width profile"));
  bind_property_default(profile_label_,std::vector<core::StrokeWidthKnot>{},[this](const auto& value) {
    core::AppearanceProperties properties; properties.stroke_width_profile=value; emit_change(properties);
  });
  material_controls_.leading(editor,profile_label_,{.animatable=true,.label=QStringLiteral("Width Profile"),
    .addresses=[&editor,selections] {
      std::vector<core::AnimationPropertyAddress> result;
      for(const auto& selection:selections()) {
        const auto* entries=editor.session.document().appearance.appearance_entries(selection.target);
        if(!entries) continue;
        const auto entry=std::ranges::find(*entries,selection.entry,&core::AppearanceEntry::id);
        if(entry==entries->end() || entry->kind!=core::AppearanceEntryKind::stroke) continue;
        for(const auto& point:entry->stroke_width_profile) {
#define WIDTH_FIELD(MEMBER,LOW,HIGH) result.push_back({selection.target.id,core::stroke_width_animation_property(entry->id,point.id,#MEMBER)});
#include "vecto/core/stroke_width_animation_fields.inc"
#undef WIDTH_FIELD
        }
      }
      return result;
    },.compound=true},std::move(changed),std::move(failed),this);
  width_profile_refresh_=[this,&editor,selections] {
    std::optional<std::vector<std::array<double,3>>> first; bool mixed{};
    for(const auto& selection:selections()) {
      const auto* entries=editor.session.displayed_document().appearance.appearance_entries(selection.target);
      if(!entries) continue;
      const auto entry=std::ranges::find(*entries,selection.entry,&core::AppearanceEntry::id);
      if(entry==entries->end() || entry->kind!=core::AppearanceEntryKind::stroke) continue;
      std::vector<std::array<double,3>> values;
      for(const auto& point:entry->stroke_width_profile) values.push_back({point.position,point.left,point.right});
      if(first && *first!=values) mixed=true;
      if(!first) first=std::move(values);
    }
    if(mixed) profile_label_->setText(QStringLiteral("—"));
    material_controls_.refresh();
  };
}

void StrokeSettingsControls::configureMaterialAnimation(core::EditorServices& editor,PathLengthGradientControls::MaterialAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed) {
  struct Binding {QComboBox* control; QWidget** label; const char* caption; const char* field; int row;};
  for(const auto& binding:std::initializer_list<Binding>{
      {type_,&type_label_,"Type","enabled",0},{mode_,&mode_label_,"Mode","mode",0}}) {
    auto* form=binding.control==mode_ ? gradient_form_ : material_form_;
    form->removeWidget(*binding.label); delete *binding.label;
    const std::string field=binding.field;
    *binding.label=material_controls_.label(editor,binding.control,QString::fromUtf8(binding.caption),
        {.animatable=true,.addresses=[addresses,field]{return addresses(field);}},changed,failed,this);
    form->addWidget(*binding.label,binding.row,0);
  }
  material_refresh_=[this,&editor,addresses] {
    for(const auto& [control,field]:std::initializer_list<std::pair<QComboBox*,const char*>>{{type_,"enabled"},{mode_,"mode"}}) {
      std::optional<core::AnimationValue> first; bool mixed{};
      for(const auto& target:addresses(field))
        if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
          if(first && *first!=*value) mixed=true;
          if(!first) first=value;
        }
      if(mixed) control->setCurrentIndex(-1);
    }
    material_controls_.refresh();
  };
  path_length_->configureMaterialAnimation(editor,std::move(addresses),std::move(changed),std::move(failed));
}

void StrokeSettingsControls::configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider fields,
    PathLengthGradientControls::StopAddresses addresses, std::function<void()> changed,
    std::function<void(QString)> failed) {
  path_length_->configureSwatchLink(editor, std::move(fields), std::move(addresses), std::move(changed),
                                    std::move(failed));
}

void StrokeSettingsControls::configureAnimation(core::EditorServices& editor,PathLengthGradientControls::StopAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed) {
  path_length_->configureAnimation(editor,std::move(addresses),std::move(changed),std::move(failed));
}

void StrokeSettingsControls::configureNoiseAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed,std::function<void()> preview) {
  path_length_->configureNoiseAnimation(editor,std::move(addresses),std::move(changed),std::move(failed),std::move(preview));
}

void StrokeSettingsControls::setEntry(const core::AppearanceEntry* entry, bool path_eligible) {
  refreshing_ = true;
  setVisible(entry && entry->kind == core::AppearanceEntryKind::stroke);
  if (entry && entry->kind == core::AppearanceEntryKind::stroke) {
    type_->setEnabled(path_eligible);
    const bool gradient = entry->path_length_material && entry->path_length_material->enabled;
    type_->setCurrentIndex(gradient ? 1 : 0);
    mode_->setCurrentIndex(gradient ? static_cast<int>(entry->path_length_material->mode) : 0);
    gradient_section_->setVisible(gradient);
    color_label_->setVisible(!gradient); color_->setVisible(!gradient);
    color_->setColor(entry->color); color_->setEntryState(true, entry->enabled);
    width_->setValue(entry->stroke_width); miter_->setValue(entry->miter_limit);
    dash_offset_->setValue(entry->dash_offset);
    pressure_influence_->setValue(entry->stroke_pressure_influence);
    use_brush_->setChecked(entry->brush_enabled);
    use_brush_->setEnabled(entry->brush_family != core::BrushFamily::none);
    remove_brush_->setEnabled(entry->brush_family != core::BrushFamily::none);
    const bool custom_width = !entry->stroke_width_profile.empty();
    profile_label_->setText(custom_width ? QStringLiteral("Custom")
                                         : QStringLiteral("Uniform"));
    reset_width_->setEnabled(custom_width);
    alignment_->setCurrentIndex(static_cast<int>(entry->stroke_alignment));
    cap_->setCurrentIndex(static_cast<int>(entry->stroke_cap));
    fit_endpoints_->setChecked(entry->stroke_fit_endpoints);
    join_->setCurrentIndex(static_cast<int>(entry->stroke_join));
    miter_->setVisible(entry->stroke_join == core::StrokeJoin::miter);
    rebuild_dash_fields(entry->dash_pattern);
    const bool expandable = entry->enabled && entry->stroke_width > 0.0 &&
        entry->stroke_alignment == core::StrokeAlignment::center;
    expand_->setEnabled(expandable);
    expand_->setToolTip(expandable ? QStringLiteral("Convert this Stroke to filled curves")
        : QStringLiteral("Expand currently supports enabled, center-aligned Strokes"));
  }
  path_length_->setEntry(entry, path_eligible);
  if(material_refresh_) material_refresh_();
  if(stroke_refresh_) stroke_refresh_();
  if(width_profile_refresh_) width_profile_refresh_();
  if(dash_refresh_) dash_refresh_();
  refreshing_ = false;
}

QComboBox* StrokeSettingsControls::combo(std::initializer_list<const char*> labels) {
  auto* result = new QComboBox(this);
  for (const auto* label : labels) result->addItem(QString::fromLatin1(label));
  return result;
}

vecto::ui::ScrubbableDoubleSpinBox* StrokeSettingsControls::number(double low, double high, double value) {
  auto* result = new vecto::ui::ScrubbableDoubleSpinBox(this);
  result->setRange(low, high); result->setDecimals(2); result->setValue(value);
  result->setDefaultValue(value);
  result->setRangeIndicatorVisible(true); return result;
}

void StrokeSettingsControls::configure_gesture_field(vecto::ui::ScrubbableDoubleSpinBox* field) {
  field->setEditingCanceledCallback([this] {
    if (callbacks_.cancel_gesture) callbacks_.cancel_gesture();
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] {
    if (callbacks_.finish_gesture) callbacks_.finish_gesture();
  });
}

void StrokeSettingsControls::rebuild_dash_fields(const std::vector<core::StrokeDashPart>& values) {
  if (dash_fields_.size() != values.size() || !dash_count_mixed_) {
    while (auto* item = dash_layout_->takeAt(0)) {
      delete item->widget(); delete item;
    }
    dash_fields_.clear();
    for (std::size_t index = 0; index < values.size(); ++index) {
      auto* field = number(0.01, 10000.0, values[index].length);
      field->setDefaultValue(index == 0 ? 8.0 : 4.0);
      field->setFieldLabel(QString::number(index+1)); field->setMinimumWidth(48);
      field->setObjectName(QStringLiteral("StrokeDashPatternValue%1").arg(index));
      field->setAccessibleName(QStringLiteral("Dash pattern value %1").arg(index + 1));
      connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,index](double value) {
        core::AppearanceProperties properties; properties.dash_edit=core::StrokeDashEdit{index,value};
        emit_stream(properties);
      });
      configure_gesture_field(field);
      if(dash_bind_) dash_bind_(field,index);
      dash_layout_->addWidget(field, 1); dash_fields_.push_back(field);
    }
    dash_count_mixed_=new QLabel(QStringLiteral("—"),dash_group_);
    dash_count_mixed_->setToolTip(QStringLiteral("Selected Strokes have different dash counts"));
    dash_layout_->addWidget(dash_count_mixed_); dash_count_mixed_->hide();
  }
  for (std::size_t index = 0; index < values.size(); ++index)
    dash_fields_[index]->setValue(values[index].length);
  remove_dash_->setEnabled(!values.empty());
}

void StrokeSettingsControls::emit_change(const core::AppearanceProperties& properties) {
  if (!refreshing_ && callbacks_.changed) callbacks_.changed(properties);
}

void StrokeSettingsControls::emit_stream(const core::AppearanceProperties& properties) {
  if (!refreshing_ && callbacks_.streamed) callbacks_.streamed(properties);
}

void StrokeSettingsControls::configureDashAnimation(core::EditorServices& editor,
    std::function<std::vector<core::AppearanceEntrySelection>()> selections,
    std::function<void()> changed,std::function<void(QString)> failed) {
  auto addresses=[&editor,selections](std::size_t index) {
    std::vector<core::AnimationPropertyAddress> result;
    for(const auto& target:selections()) {
      const auto* entries=editor.session.document().appearance.appearance_entries(target.target);
      if(!entries) continue;
      const auto entry=std::ranges::find(*entries,target.entry,&core::AppearanceEntry::id);
      if(entry==entries->end() || entry->kind!=core::AppearanceEntryKind::stroke || index>=entry->dash_pattern.size()) continue;
      result.push_back({target.target.id,core::stroke_dash_animation_property(entry->id,entry->dash_pattern[index].id)});
    }
    return result;
  };
  dash_bind_=[this,&editor,addresses,changed,failed](ui::ScrubbableDoubleSpinBox* field,std::size_t index) {
    dash_bindings_.leading(editor,field,{.animatable=true,.label=field->accessibleName(),
        .addresses=[addresses,index]{return addresses(index);}},changed,failed,field);
  };
  for(std::size_t i=0;i<dash_fields_.size();++i) dash_bind_(dash_fields_[i],i);
  dash_refresh_=[this,&editor,addresses,selections] {
    std::optional<std::size_t> count; bool mixed{};
    for(const auto& target:selections()) {
      const auto* entries=editor.session.document().appearance.appearance_entries(target.target);
      if(!entries) continue;
      const auto entry=std::ranges::find(*entries,target.entry,&core::AppearanceEntry::id);
      if(entry==entries->end() || entry->kind!=core::AppearanceEntryKind::stroke) continue;
      if(count && *count!=entry->dash_pattern.size()) mixed=true;
      if(!count) count=entry->dash_pattern.size();
    }
    if(dash_count_mixed_) dash_count_mixed_->setVisible(mixed);
    remove_dash_->setEnabled(!addresses(0).empty());
    for(std::size_t i=0;i<dash_fields_.size();++i)
      show_component_numeric_mixed(*dash_fields_[i],editor.session.displayed_document(),addresses(i));
    dash_bindings_.refresh();
  };
}

}  // namespace vecto::ui::windows
