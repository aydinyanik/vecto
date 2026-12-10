// Center-only presentation; all controls retain the existing draft/edit paths.
  s.settings_tabs=new QTabWidget(content); s.settings_tabs->setObjectName("OutputSettingsTabs");
  s.settings_tabs->setProperty("renderSettingsTabs",true);
  s.settings_tabs->tabBar()->setProperty("renderSettingsTabs",true);
  s.settings_tabs->tabBar()->setObjectName("OutputSettingsTabBar");
  s.settings_tabs->tabBar()->setExpanding(false);
  s.settings_tabs->setDocumentMode(true);
  s.settings_tabs->tabBar()->setDrawBase(false);
  // Destination stays visible above every tab.
  auto* path_rows=new QVBoxLayout; path_rows->setContentsMargins(2,4,2,0);
  center_rows->addLayout(path_rows);
  center_rows->addWidget(s.settings_tabs,1);
  const auto tab=[&](const QString& title) {
    auto* scroll=new QScrollArea(s.settings_tabs);
    scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
    auto* body=new QWidget(scroll); auto* fields=new QVBoxLayout(body);
    fields->setContentsMargins(2,16,2,2); fields->setSpacing(14);
    fields->setAlignment(Qt::AlignTop); fields->setSizeConstraint(QLayout::SetMinimumSize);
    scroll->setWidget(body); s.settings_tabs->addTab(scroll,title);
    return fields;
  };
  const auto card=[](QWidget* parent,const QString& title) {
    auto* group=new QGroupBox(title,parent); group->setProperty("renderSettingsGroup",true);
    auto* fields=new QVBoxLayout(group); fields->setContentsMargins(16,38,16,16);
    fields->setSpacing(12); fields->setAlignment(Qt::AlignTop);
    return fields;
  };
  auto* artboard_rows=tab(QStringLiteral("Artboard"));
  auto* frame_page=tab(QStringLiteral("Frame && Range"));
  auto* output_page=tab(QStringLiteral("Output"));
  auto* color_page=tab(QStringLiteral("Color"));
  auto* timeline_rows=card(frame_page->parentWidget(),QStringLiteral("TIMELINE"));
  frame_page->addWidget(timeline_rows->parentWidget());
  auto* frame_rows=card(frame_page->parentWidget(),QStringLiteral("RENDER RANGE"));
  frame_page->addWidget(frame_rows->parentWidget());
  auto* color_rows=card(color_page->parentWidget(),QStringLiteral("COLOR MANAGEMENT"));
  color_page->addWidget(color_rows->parentWidget());
  setup_artboard_settings(artboard_rows,timeline_rows,color_rows);
  s.color_info=new QLabel(content); s.color_info->setWordWrap(true); color_rows->addWidget(s.color_info);

  auto* output_grid=new QGridLayout; output_grid->setSpacing(14);
  output_grid->setColumnStretch(0,1); output_grid->setColumnStretch(1,1);
  output_page->addLayout(output_grid);
  auto* format_rows=card(output_page->parentWidget(),QStringLiteral("FORMAT"));
  auto* quality_rows=card(output_page->parentWidget(),QStringLiteral("QUALITY"));
  auto* destination_rows=card(output_page->parentWidget(),QStringLiteral("DESTINATION"));
  output_grid->addWidget(format_rows->parentWidget(),0,0);
  output_grid->addWidget(quality_rows->parentWidget(),0,1);
  output_grid->addWidget(destination_rows->parentWidget(),1,0,1,2);
  s.format_fields=new QFormLayout; s.format_fields->setSpacing(12);
  s.format_fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  format_rows->addLayout(s.format_fields);

  s.sizing=new QComboBox(content); s.sizing->setObjectName("OutputSizing");
  s.sizing->setAccessibleName(QStringLiteral("Output sizing mode"));
  s.sizing->addItems({QStringLiteral("Scale"),QStringLiteral("Exact width"),QStringLiteral("Exact height")});
  bind_combo_default(s.sizing,0);
  s.sizing->setToolTip(QStringLiteral("Aspect ratio is locked; the companion dimension rounds up"));
  auto* sizing_row=new QHBoxLayout;
  sizing_row->addWidget(new QLabel(QStringLiteral("Sizing"),content)); sizing_row->addWidget(s.sizing,1);
  quality_rows->addLayout(sizing_row);
  s.scale=new ScrubbableDoubleSpinBox(content); s.scale->setObjectName("OutputScale");
  s.scale->setFieldLabel(QStringLiteral("Scale")); s.scale->setAccessibleName(QStringLiteral("Output scale percent"));
  s.scale->setRange(1,800); s.scale->setDecimals(1); s.scale->setSingleStep(1); s.scale->setScrubStep(1);
  s.scale->setDefaultValue(100); s.scale->setValue(100); s.scale->setSuffix(QStringLiteral(" %"));
  quality_rows->addWidget(s.scale);
  auto* dimensions=new QHBoxLayout;
  const auto pixel_field=[&](const char* name,const QString& label) {
    auto* field=new ScrubbableDoubleSpinBox(content); field->setObjectName(name);
    field->setFieldLabel(label); field->setAccessibleName(QStringLiteral("Output %1 pixels").arg(label.toLower()));
    field->setRange(1,16384); field->setDecimals(0);
    // Pixel requests are integral even internally; there is no subpixel output size.
    field->QDoubleSpinBox::setDecimals(0);
    field->setSingleStep(1); field->setScrubStep(1); field->setScrubModifierSteps(1,10);
    field->setSuffix(QStringLiteral(" px")); dimensions->addWidget(field); return field;
  };
  s.width=pixel_field("OutputWidth",QStringLiteral("Width"));
  s.height=pixel_field("OutputHeight",QStringLiteral("Height"));
  quality_rows->addLayout(dimensions);
  s.frame_info=new QLabel(content); s.frame_info->setWordWrap(true); quality_rows->addWidget(s.frame_info);
#include "output_panel_encoding.inc"
  setup_request(frame_rows,destination_rows,path_rows);
  s.destination_info=new QLabel(content); s.destination_info->setObjectName("OutputDestinationInfo");
  s.destination_info->setWordWrap(true); destination_rows->addWidget(s.destination_info);
