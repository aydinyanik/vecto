// Constructor layout: keep the shared output worker and field transactions in OutputPanel.
  auto* layout=new QVBoxLayout(this); layout->setContentsMargins(4,4,4,4); layout->setSpacing(4);
  // Reuse the main-window controls and its logical-screen grab-offset handling.
  auto* preset_frame=new WindowHeader(this); preset_frame->setObjectName("header");
  preset_frame->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  auto* preset_bar=new QHBoxLayout(preset_frame);
  preset_bar->setContentsMargins(12,8,WindowHeader::controls_width+8,8);
  auto* title=new QLabel(QStringLiteral("Render Settings"),preset_frame); title->setObjectName("OutputWindowTitle");
  preset_bar->addWidget(title); preset_bar->addSpacing(16);
  preset_bar->addWidget(new QLabel(QStringLiteral("Preset"),preset_frame));
  s.preset_choice=new QComboBox(preset_frame); s.preset_choice->setObjectName("OutputPresetChoice");
  s.preset_choice->setAccessibleName(QStringLiteral("Named output preset")); s.preset_choice->setMinimumWidth(260);
  preset_bar->addWidget(s.preset_choice);
  s.save_preset=new QPushButton(QStringLiteral("Save As…"),preset_frame); s.save_preset->setObjectName("SaveOutputPreset");
  s.manage_preset=new QPushButton(QStringLiteral("Manage…"),preset_frame); s.manage_preset->setObjectName("ManageOutputPresets");
  for(auto* button:{s.save_preset,s.manage_preset}) { button->setAutoDefault(false); preset_bar->addWidget(button); }
  preset_bar->addStretch(); layout->addWidget(preset_frame);
  auto* columns=new QSplitter(Qt::Horizontal,this); columns->setObjectName("OutputColumns");
  columns->setChildrenCollapsible(false); columns->setHandleWidth(4); layout->addWidget(columns,1);
  const auto pane=[&](const char* name,int minimum,bool scrollable=true) {
    auto* frame=new QFrame(columns); frame->setObjectName(name); frame->setProperty("outputPane",true);
    frame->setProperty("workspacePanelContent",true);
    frame->setMinimumWidth(minimum);
    auto* outer=new QVBoxLayout(frame); outer->setContentsMargins(4,4,4,4);
    auto* body=new QWidget(frame); auto* body_rows=new QVBoxLayout(body);
    body_rows->setContentsMargins(8,8,8,8); body_rows->setSpacing(10);
    if(scrollable) {
      auto* scroll=new QScrollArea(frame); scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
      body_rows->setAlignment(Qt::AlignTop); body_rows->setSizeConstraint(QLayout::SetMinimumSize);
      scroll->setWidget(body); outer->addWidget(scroll);
    } else outer->addWidget(body);
    columns->addWidget(frame);
    return body_rows;
  };
  auto* left_rows=pane("OutputArtboardPane",210,false);
  auto* center_rows=pane("OutputSettingsPane",380,false);
  auto* right_rows=pane("OutputReviewPane",370);
  columns->setStretchFactor(0,0); columns->setStretchFactor(1,3); columns->setStretchFactor(2,2);
  columns->setSizes({230,690,480});
  const auto section=[](QVBoxLayout* parent_rows,const QString& title,bool fill_available_height=false) {
    auto* body=new QWidget; auto* fields=new QVBoxLayout(body);
    fields->setContentsMargins(4,6,4,8); fields->setSpacing(9);
    auto* group=new CollapsibleAttributeSection(title,body,parent_rows->parentWidget(),fill_available_height,
                                                !parent_rows->isEmpty());
    group->setSizePolicy(QSizePolicy::Preferred,fill_available_height?QSizePolicy::Expanding:QSizePolicy::Maximum);
    parent_rows->addWidget(group,fill_available_height?1:0);
    return fields;
  };
  setup_artboards(left_rows->parentWidget(),section(left_rows,QStringLiteral("Artboards"),true));
  setup_render_settings(section(left_rows,QStringLiteral("Render Settings")),left_rows);
  auto* content=center_rows->parentWidget(); auto* rows=center_rows;
