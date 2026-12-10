#include "lottie_export_window_state.hpp"
#include "application_settings.hpp"
#include "vecto/core/editor.hpp"
#include <QtGui/QStandardItemModel>
#include <QtGui/QScreen>
#include <QtWidgets/QHeaderView>
#include "lottie_export_widgets.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "window_header.hpp"
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtWidgets/QScrollArea>

namespace vecto::ui::windows {
namespace {
QWidget* transparent(QWidget* parent) {
  auto* widget=new QWidget(parent);widget->setProperty("lottieTransparent",true);return widget;
}
QLabel* label(const QString& text,QWidget* parent,bool muted=false) {
  auto* value=new QLabel(text,parent);value->setTextFormat(Qt::PlainText);
  value->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Minimum);
  if(muted)value->setProperty("tone","muted");return value;
}
QPushButton* button(const char* name,const QString& text,QStringView icon,QWidget* parent) {
  auto* value=new QPushButton(text,parent);value->setObjectName(name);value->setAutoDefault(false);
  value->setIcon(ui_icon(icon,{16,16},"#DADDD3",parent->devicePixelRatioF()));value->setIconSize({16,16});return value;
}
void divider(QVBoxLayout* layout) {
  auto* line=new QFrame;line->setProperty("lottieDivider",true);layout->addWidget(line);
}
QWidget* section_header(const QString& text,QWidget* parent) {
  auto* header=transparent(parent);header->setProperty("lottiePanelHeader",true);
  auto* layout=new QHBoxLayout(header);layout->setContentsMargins(16,0,12,0);layout->setSpacing(8);
  auto* title=label(text,header);title->setProperty("heading",true);layout->addWidget(title);header->setMinimumHeight(36);
  return header;
}
}
void LottieExportWindow::setup_layout() {
  auto& s=*state_;
  setObjectName("LottieExportWindow");setWindowTitle(QStringLiteral("Vecto — Lottie Export"));setModal(false);
  setStyleSheet(product_theme()+lottie_ui::theme());setPalette(product_palette());setMinimumSize(660,480);
  QSize initial_size(1200,760);
  if(parentWidget())initial_size=initial_size.boundedTo(parentWidget()->window()->size());
  if(const auto* target_screen=parentWidget()?parentWidget()->screen():screen())
    initial_size=initial_size.boundedTo(target_screen->availableGeometry().size()-QSize(40,60));
  resize(initial_size);
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(16,16,16,0);layout->setSpacing(14);
  s.heading=transparent(this);s.heading_layout=new QGridLayout(s.heading);s.heading_layout->setContentsMargins(8,0,8,0);
  s.heading_layout->setHorizontalSpacing(28);s.heading_layout->setVerticalSpacing(12);
  auto* artboard=transparent(s.heading);auto* name_layout=new QVBoxLayout(artboard);name_layout->setContentsMargins(0,0,0,0);name_layout->setSpacing(5);
  s.title=label(QStringLiteral("Current artboard"),artboard);s.title->setObjectName("LottieArtboardTitle");s.title->setWordWrap(true);
  s.header=label({},artboard,true);s.header->setObjectName("LottieHeader");s.header->setWordWrap(true);
  s.header->setTextInteractionFlags(Qt::TextSelectableByMouse);name_layout->addWidget(s.title);name_layout->addWidget(s.header);
  s.heading_layout->addWidget(artboard,0,0);s.heading_layout->setColumnStretch(0,1);
  s.profile=transparent(s.heading);auto* profiles=new QHBoxLayout(s.profile);profiles->setContentsMargins(0,0,0,0);profiles->setSpacing(12);
  profiles->addWidget(label(QStringLiteral("Target"),s.profile,true));
  // Versioned capability profiles; pending (untested) players are listed but not selectable.
  s.target=new QComboBox(s.profile);s.target->setObjectName("LottieProfile");s.target->setAccessibleName(QStringLiteral("Lottie target profile"));
  for(const auto& profile:application::lottie_profiles()) {
    const bool ready=profile.status==application::LottieProfileStatus::desktop_qualified;
    s.target->addItem(QString::fromUtf8(profile.name.data(),qsizetype(profile.name.size()))+(ready?QString{}:QStringLiteral(" (pending)")),
        QString::fromUtf8(profile.id.data(),qsizetype(profile.id.size())));
    const auto tip=QStringLiteral("%1 %2 · %3\n%4").arg(QString::fromUtf8(profile.player.data(),qsizetype(profile.player.size())),
        QString::fromUtf8(profile.version.data(),qsizetype(profile.version.size())),QString::fromUtf8(profile.backend.data(),qsizetype(profile.backend.size())),
        QString::fromUtf8(profile.qualification.data(),qsizetype(profile.qualification.size())));
    s.target->setItemData(s.target->count()-1,tip,Qt::ToolTipRole);
    if(!ready)if(auto* model=qobject_cast<QStandardItemModel*>(s.target->model()))model->item(s.target->count()-1)->setEnabled(false);
  }
  profiles->addWidget(s.target,0,Qt::AlignVCenter);
  profiles->addSpacing(8);auto* quality_label=label(QStringLiteral("Quality"),s.profile,true);profiles->addWidget(quality_label);
  s.quality=new QComboBox(s.profile);s.quality->setObjectName("LottieQuality");s.quality->setAccessibleName(QStringLiteral("Lottie export quality"));
  for(const auto quality:{application::LottieQuality::high,application::LottieQuality::balanced})
    s.quality->addItem(QString::fromStdString(std::string(application::lottie_quality_name(quality))),int(quality));
  s.quality->setToolTip(QStringLiteral("High: tighter conversion tolerances. Balanced: fewer sampled keys and gradient stops.\nExact native curves are preserved at either setting. The document is never changed."));
  quality_label->setBuddy(s.quality);profiles->addWidget(s.quality);
  auto* fps_label=label(QStringLiteral("FPS"),s.profile,true);profiles->addWidget(fps_label);
  s.fps=new QComboBox(s.profile);s.fps->setObjectName("LottieFrameRate");s.fps->setAccessibleName(QStringLiteral("Lottie output frame rate"));
  for(const double fps:application::lottie_output_fps_choices)
    s.fps->addItem(fps>0?QString::number(fps):QStringLiteral("Artboard"),fps);
  s.fps->setToolTip(QStringLiteral("Output composition frame rate. Keys keep their time in seconds, so duration is unchanged;\nthis is not a request to store a key every frame. The document FPS is never changed."));
  fps_label->setBuddy(s.fps);profiles->addWidget(s.fps);
  auto* delivery_label=label(QStringLiteral("Images"),s.profile,true);profiles->addWidget(delivery_label);
  s.delivery=new QComboBox(s.profile);s.delivery->setObjectName("LottieAssetDelivery");s.delivery->setAccessibleName(QStringLiteral("Lottie image asset delivery"));
  for(const auto delivery:{application::LottieAssetDelivery::embedded,application::LottieAssetDelivery::sidecar})
    s.delivery->addItem(QString::fromStdString(std::string(application::lottie_asset_delivery_name(delivery))),int(delivery));
  s.delivery->setToolTip(QStringLiteral("Embedded: one self-contained JSON with PNG data URIs.\nSidecar files: the JSON references content-named PNGs in an images/ folder beside it,\npublished together; existing different files are never overwritten. Vector-only exports are identical."));
  delivery_label->setBuddy(s.delivery);profiles->addWidget(s.delivery);
  profiles->addSpacing(12);s.analyze=button("LottieAnalyze",QStringLiteral("Analyze again"),u"repeat",s.profile);
  s.analyze->setIcon(ui_icon(u"repeat",{20,20},"#FFB34D",devicePixelRatioF()));profiles->addWidget(s.analyze);
  s.heading_layout->addWidget(s.profile,0,1);layout->addWidget(s.heading);setup_recipes(layout);
  s.quality_summary=label({},this,true);s.quality_summary->setObjectName("LottieQualitySummary");s.quality_summary->setWordWrap(true);
  s.quality_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(s.quality_summary);

  auto* strip=new QFrame(this);strip->setObjectName("LottieSummaryStrip");s.summary_layout=new QGridLayout(strip);
  // This strip reflows below the wide breakpoint; its current row must not set the dialog's minimum width.
  strip->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);s.summary_layout->setSizeConstraint(QLayout::SetNoConstraint);
  s.summary_layout->setContentsMargins(8,10,10,10);s.summary_layout->setHorizontalSpacing(0);s.summary_layout->setVerticalSpacing(4);
  for(std::size_t i=0;i<s.summary_values.size();++i) {
    auto* cell=transparent(strip);auto* metric=new QHBoxLayout(cell);metric->setContentsMargins(0,0,0,0);metric->setSpacing(6);
    if(i==1 || i==2) {
      auto* icon=new QLabel(cell);icon->setFixedSize(20,20);lottie_ui::set_status_label_icon(*icon,i==1?application::LottieStatus::blocked:application::LottieStatus::vector_conversion);
      metric->addSpacing(12);metric->addWidget(icon);
    }
    auto* value=label(QStringLiteral("—"),cell);value->setTextFormat(Qt::RichText);value->setProperty("lottieMetric",true);
    if(i==1 || i==2)lottie_ui::set_status_label_color(*value,i==1?application::LottieStatus::blocked:application::LottieStatus::vector_conversion);
    metric->addWidget(value);s.summary_values[i]=value;s.summary_cells[i]=cell;s.summary_layout->addWidget(cell,0,int(i));
  }
  s.summary_cells[0]->setToolTip(QStringLiteral("Authored objects in the captured artboard; tags and output-only bookkeeping are counted separately."));
  s.analysis_state=label(QStringLiteral("Pending analysis"),strip,true);s.analysis_state->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
  s.summary_layout->addWidget(s.analysis_state,0,5);s.summary_layout->setColumnStretch(5,1);layout->addWidget(strip);

  s.compact_tabs=new QTabBar(this);s.compact_tabs->setObjectName("LottieCompactTabs");s.compact_tabs->setExpanding(true);s.compact_tabs->setDrawBase(false);
  s.compact_tabs->addTab(QStringLiteral("Artboard hierarchy"));s.compact_tabs->addTab(QStringLiteral("Export breakdown"));
  s.compact_tabs->addTab(QStringLiteral("Details"));s.compact_tabs->setCurrentIndex(1);s.compact_tabs->hide();layout->addWidget(s.compact_tabs);
  s.splitter=new QSplitter(this);s.splitter->setHandleWidth(12);s.splitter->setChildrenCollapsible(false);layout->addWidget(s.splitter,1);
  const auto panel=[&] {
    auto* frame=new QFrame(s.splitter);frame->setProperty("lottiePanel",true);frame->setMinimumWidth(200);
    auto* rows=new QVBoxLayout(frame);rows->setContentsMargins(1,1,1,1);rows->setSpacing(0);return rows;
  };
  auto* left=panel();s.hierarchy_header=section_header(QStringLiteral("Artboard hierarchy"),left->parentWidget());left->addWidget(s.hierarchy_header);
  auto* search_controls=transparent(left->parentWidget());s.search_layout=new QBoxLayout(QBoxLayout::TopToBottom,search_controls);
  s.search_layout->setContentsMargins(12,12,12,10);s.search_layout->setSpacing(8);
  s.search=new QLineEdit(search_controls);s.search->setPlaceholderText(QStringLiteral("Search objects or diagnostics"));
  s.search->addAction(ui_icon(u"search",{16,16},"#A9ADA4",devicePixelRatioF()),QLineEdit::LeadingPosition);s.search->setClearButtonEnabled(true);
  s.search->setAccessibleName(QStringLiteral("Search Lottie report"));s.search->setObjectName("LottieSearch");s.search_layout->addWidget(s.search);
  // Keep the styled text/icon minimum when the compact search row reflows.
  s.search->setMinimumHeight(s.search->minimumSizeHint().height());
  s.filter=new QComboBox(search_controls);s.filter->setObjectName("LottieStatusFilter");s.filter->setAccessibleName(QStringLiteral("Filter conversion status"));
  s.filter->addItems({QStringLiteral("All statuses"),QStringLiteral("Native"),QStringLiteral("Vector conversion"),QStringLiteral("Raster fallback"),
      QStringLiteral("Blocked"),QStringLiteral("Not in output")});
  s.search_layout->addWidget(s.filter);left->addWidget(search_controls);
  s.hierarchy=new lottie_ui::Tree(left->parentWidget());s.hierarchy->setObjectName("LottieHierarchy");s.hierarchy->setColumnCount(1);
  s.hierarchy->setHeaderHidden(true);s.hierarchy->setIndentation(20);s.hierarchy->setMinimumHeight(38);
  s.hierarchy->setItemDelegate(new lottie_ui::RowDelegate(true,s.hierarchy));left->addWidget(s.hierarchy,1);
  auto* legend=transparent(left->parentWidget());auto* legend_layout=new QHBoxLayout(legend);legend_layout->setContentsMargins(12,12,12,12);legend_layout->setSpacing(6);
  for(const auto state:{application::LottieStatus::native,application::LottieStatus::vector_conversion,
      application::LottieStatus::raster_fallback,application::LottieStatus::blocked}) {
    auto* icon=new QLabel(legend);icon->setFixedSize(16,16);lottie_ui::set_status_label_icon(*icon,state);legend_layout->addWidget(icon);
    auto* text=label(state==application::LottieStatus::vector_conversion?QStringLiteral("Vector"):
        state==application::LottieStatus::raster_fallback?QStringLiteral("Raster"):lottie_ui::status_text(state),legend,true);
    text->setToolTip(lottie_ui::status_text(state));legend_layout->addWidget(text);
  }
  legend_layout->addStretch();
  left->addWidget(legend);

  auto* center=panel();auto* center_header=section_header(QStringLiteral("Export breakdown"),center->parentWidget());
  s.order=new QTabBar(center_header);s.order->setObjectName("LottieOrder");s.order->setAccessibleName(QStringLiteral("Report ordering"));
  s.order->addTab(QStringLiteral("By size"));s.order->addTab(QStringLiteral("Hierarchy"));s.order->setExpanding(false);s.order->setDrawBase(false);
  static_cast<QHBoxLayout*>(center_header->layout())->addWidget(s.order);center->addWidget(center_header);
  s.empty=label({},center->parentWidget());s.empty->setObjectName("LottieEmpty");s.empty->setWordWrap(true);s.empty->hide();center->addWidget(s.empty);
  s.report=new lottie_ui::Tree(center->parentWidget());s.report->setObjectName("LottieReport");
  s.report->setHeaderLabels({QStringLiteral("Object / output"),QStringLiteral("Status"),QStringLiteral("Raw size"),QStringLiteral("Keys"),QStringLiteral("Paths")});
  s.report->headerItem()->setToolTip(3,QStringLiteral("Stored export keyframes, distinct from evaluation samples"));
  s.report->setItemDelegate(new lottie_ui::RowDelegate(false,s.report));center->addWidget(s.report,1);
  for(auto* tree:{s.hierarchy,s.report}) {
    // The breakdown takes several rows for one recipe choice; the hierarchy navigates one source.
    tree->setPalette(product_palette());tree->setSelectionMode(tree==s.report?QAbstractItemView::ExtendedSelection:QAbstractItemView::SingleSelection);tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree->setUniformRowHeights(true);tree->setMouseTracking(true);tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    tree->header()->setStretchLastSection(false);tree->header()->setSectionResizeMode(QHeaderView::Interactive);
    tree->header()->setSectionResizeMode(0,QHeaderView::Stretch);tree->header()->setMinimumSectionSize(58);
  }
  s.report->setColumnWidth(1,178);s.report->setColumnWidth(2,178);s.report->setColumnWidth(3,62);s.report->setColumnWidth(4,62);
  s.report->setSortingEnabled(true);s.report->sortItems(2,Qt::DescendingOrder);
  auto* note_box=transparent(center->parentWidget());auto* note_layout=new QHBoxLayout(note_box);note_layout->setContentsMargins(16,10,16,10);
  s.report_note=label(QStringLiteral("Waiting for analysis"),note_box,true);s.report_note->setWordWrap(true);note_layout->addWidget(s.report_note);center->addWidget(note_box);

  auto* right=panel();auto* scroll=new QScrollArea(right->parentWidget());scroll->setObjectName("LottieDetails");scroll->setWidgetResizable(true);
  s.detail=scroll;s.detail->installEventFilter(this);s.detail_body=transparent(scroll);auto* detail_layout=new QVBoxLayout(s.detail_body);detail_layout->setContentsMargins(18,18,18,20);detail_layout->setSpacing(14);
  detail_layout->setSizeConstraint(QLayout::SetMinAndMaxSize);
  auto* identity=transparent(s.detail_body);auto* identity_layout=new QGridLayout(identity);identity_layout->setContentsMargins(0,0,0,0);identity_layout->setHorizontalSpacing(14);identity_layout->setVerticalSpacing(8);
  s.detail_icon=new QLabel(identity);s.detail_icon->setFixedSize(36,36);identity_layout->addWidget(s.detail_icon,0,0,2,1,Qt::AlignTop);
  s.detail_name=label(QStringLiteral("Select a contribution"),identity);s.detail_name->setObjectName("LottieDetailName");s.detail_name->setWordWrap(true);identity_layout->addWidget(s.detail_name,0,1);
  s.detail_status=label({},identity);s.detail_status->setObjectName("LottieDetailBadge");identity_layout->addWidget(s.detail_status,1,1,1,1,Qt::AlignLeft);
  s.breadcrumb=label({},identity,true);s.breadcrumb->setWordWrap(true);identity_layout->addWidget(s.breadcrumb,2,1);identity_layout->setColumnStretch(1,1);detail_layout->addWidget(identity);divider(detail_layout);
  s.reason_title=label({},s.detail_body);s.reason_title->setProperty("heading",true);s.reason_title->setWordWrap(true);detail_layout->addWidget(s.reason_title);
  s.reason=label({},s.detail_body,true);s.reason->setWordWrap(true);s.reason->setTextInteractionFlags(Qt::TextSelectableByMouse);detail_layout->addWidget(s.reason);divider(detail_layout);
  auto* impact_title=label(QStringLiteral("Export impact"),s.detail_body);impact_title->setProperty("heading",true);detail_layout->addWidget(impact_title);
  auto* impact=new QGridLayout;impact->setHorizontalSpacing(18);impact->setVerticalSpacing(9);
  const QStringList impact_names{QStringLiteral("Own raw size"),QStringLiteral("Including descendants"),QStringLiteral("Stored paths"),QStringLiteral("Stored keyframes"),QStringLiteral("Final samples"),QStringLiteral("Playback rate"),QStringLiteral("Source revision")};
  int impact_row{};
  for(int i=0;i<impact_names.size();++i) {
    s.impact_values[std::size_t(i)]=label(QStringLiteral("—"),s.detail_body);
    if(i==1 || i==6)continue;
    auto* caption=label(impact_names[i],s.detail_body,true);caption->setWordWrap(true);impact->addWidget(caption,impact_row,0);
    impact->addWidget(s.impact_values[std::size_t(i)],impact_row++,1,Qt::AlignRight);
  }
  impact->setColumnStretch(0,1);detail_layout->addLayout(impact);
  auto* costs=transparent(s.detail_body);auto* cost_layout=new QGridLayout(costs);cost_layout->setContentsMargins(0,0,0,0);cost_layout->setVerticalSpacing(8);
  const QStringList cost_names{QStringLiteral("Geometry"),QStringLiteral("Transforms"),QStringLiteral("Styles"),QStringLiteral("Metadata"),QStringLiteral("Asset envelopes")};
  for(int i=0;i<cost_names.size();++i) {
    cost_layout->addWidget(label(cost_names[i],costs,true),i,0);s.cost_values[std::size_t(i)]=label(QStringLiteral("—"),costs);
    cost_layout->addWidget(s.cost_values[std::size_t(i)],i,1,Qt::AlignRight);
  }
  for(const auto [index,row]:{std::pair{1,5},std::pair{6,6}}) {
    cost_layout->addWidget(label(impact_names[index],costs,true),row,0);cost_layout->addWidget(s.impact_values[std::size_t(index)],row,1,Qt::AlignRight);
  }
  s.source_info=label({},costs,true);s.source_info->setWordWrap(true);s.source_info->setTextInteractionFlags(Qt::TextSelectableByMouse);cost_layout->addWidget(s.source_info,7,0,1,2);
  auto* cost_toggle=new QToolButton(s.detail_body);cost_toggle->setObjectName("LottieCostToggle");cost_toggle->setText(QStringLiteral("Byte attribution"));
  cost_toggle->setCheckable(true);cost_toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);cost_toggle->setArrowType(Qt::RightArrow);
  detail_layout->addWidget(cost_toggle);detail_layout->addWidget(costs);costs->hide();
  connect(cost_toggle,&QToolButton::toggled,this,[cost_toggle,costs](bool expanded){costs->setVisible(expanded);cost_toggle->setArrowType(expanded?Qt::DownArrow:Qt::RightArrow);});
  s.advice=label({},s.detail_body);s.advice->setObjectName("LottieAdvice");s.advice->setWordWrap(true);detail_layout->addWidget(s.advice);
  // Per-row recipe choices, one labeled combo per line; each row shows when a selected row is eligible.
  s.choices_row=transparent(s.detail_body);auto* choices=new QVBoxLayout(s.choices_row);choices->setContentsMargins(0,0,0,0);
  choices->setSpacing(6);
  std::vector<QLabel*> captions;
  const auto choice=[&](const QString& name,const char* object,QComboBox*& combo) {
    auto* holder=transparent(s.choices_row);auto* layout=new QHBoxLayout(holder);layout->setContentsMargins(0,0,0,0);layout->setSpacing(10);
    auto* caption=label(name,holder,true);combo=new QComboBox(holder);combo->setObjectName(object);combo->setAccessibleName(name);
    caption->setBuddy(combo);captions.push_back(caption);layout->addWidget(caption);layout->addWidget(combo,1);choices->addWidget(holder);return holder;
  };
  choice(QStringLiteral("Output"),"LottieOutputChoice",s.output_choice);
  s.output_choice->addItem(QStringLiteral("Included"),1);s.output_choice->addItem(QStringLiteral("Excluded · still feeds consumers"),2);
  s.density_choice=choice(QStringLiteral("Raster resolution"),"LottieRasterDensity",s.raster_density);
  s.raster_density->addItem(QStringLiteral("1× · output scale"),1);s.raster_density->addItem(QStringLiteral("2×"),2);s.raster_density->addItem(QStringLiteral("4×"),4);
  // Aligned combos: every caption takes the widest caption's width.
  int caption_width{};for(auto* caption:captions)caption_width=std::max(caption_width,caption->sizeHint().width());
  for(auto* caption:captions)caption->setMinimumWidth(caption_width);
  detail_layout->addWidget(s.choices_row);s.choices_row->hide();
  connect(s.output_choice,&QComboBox::activated,this,[this](int index){const int value=state_->output_choice->itemData(index).toInt();if(value)apply_output_choice(value==2);});
  connect(s.raster_density,&QComboBox::activated,this,[this](int index){const int density=state_->raster_density->itemData(index).toInt();if(density)apply_raster_density(density);});
  s.detail_actions=new QBoxLayout(QBoxLayout::LeftToRight);s.detail_actions->setSpacing(10);
  s.locate_button=button("LottieLocate",QStringLiteral("Locate in artboard"),u"focus",s.detail_body);
  s.preview_conversion=button("LottiePreviewConversion",QStringLiteral("Preview conversion"),u"play",s.detail_body);
  s.detail_actions->addWidget(s.locate_button);s.detail_actions->addWidget(s.preview_conversion);detail_layout->addLayout(s.detail_actions);
  detail_layout->addStretch();detail_layout->addWidget(label(QStringLiteral("Source artboard remains editable"),s.detail_body,true));
  scroll->setWidget(s.detail_body);right->addWidget(scroll);

  s.footer=transparent(this);s.footer->setObjectName("LottieFooter");s.footer_layout=new QGridLayout(s.footer);s.footer_layout->setContentsMargins(8,12,8,12);s.footer_layout->setHorizontalSpacing(20);
  auto* messages=transparent(s.footer);auto* message_layout=new QVBoxLayout(messages);message_layout->setContentsMargins(0,0,0,0);message_layout->setSpacing(4);
  s.summary=label(QStringLiteral("Analyze the current artboard"),messages);s.summary->setObjectName("LottieSummary");s.summary->setWordWrap(true);message_layout->addWidget(s.summary);
  s.status=label({},messages,true);s.status->setObjectName("LottieStatus");s.status->setWordWrap(true);s.status->setTextInteractionFlags(Qt::TextSelectableByMouse);message_layout->addWidget(s.status);
  s.footer_layout->addWidget(messages,0,0);s.footer_layout->setColumnStretch(0,1);
  s.footer_actions=transparent(s.footer);auto* actions=new QHBoxLayout(s.footer_actions);actions->setContentsMargins(0,0,0,0);actions->setSpacing(10);
  s.cancel=button("LottieCancel",QStringLiteral("Cancel"),u"x",s.footer_actions);actions->addWidget(s.cancel);
  s.save_report=button("LottieSaveReport",QStringLiteral("Save report…"),u"save",s.footer_actions);actions->addWidget(s.save_report);
  s.preview=button("LottiePreview",QStringLiteral("Preview in browser"),u"play",s.footer_actions);actions->addWidget(s.preview);
  s.native_preview=button("LottieSkottiePreview",QStringLiteral("Preview in Skottie"),u"play",s.footer_actions);actions->addWidget(s.native_preview);
  s.export_json=button("LottieExportJson",QStringLiteral("Export Lottie…"),u"square-arrow-right-exit",s.footer_actions);actions->addWidget(s.export_json);
  s.footer_layout->addWidget(s.footer_actions,0,1);layout->addWidget(s.footer);
  auto settings=application_settings();restoreGeometry(settings.value("lottie/geometry").toByteArray());
  const auto widths=settings.value("lottie/paneWidths").toList();
  if(widths.size()==3 && std::ranges::all_of(widths,[](const QVariant& value){return value.toInt()>0;}))
    s.wide_sizes={widths[0].toInt(),widths[1].toInt(),widths[2].toInt()};
  s.splitter->setSizes(s.wide_sizes);
  connect(s.compact_tabs,&QTabBar::currentChanged,this,[this]{adapt_layout();});
  connect(s.splitter,&QSplitter::splitterMoved,this,[this]{if(!state_->compact)state_->wide_sizes=state_->splitter->sizes();});
  install_scrollbar_hover_cursors(*this);install_title_bar(*this,QStringLiteral("Lottie Export"));adapt_layout();
  QWidget::setTabOrder(s.quality,s.analyze);QWidget::setTabOrder(s.analyze,s.search);QWidget::setTabOrder(s.search,s.filter);QWidget::setTabOrder(s.filter,s.hierarchy);
  QWidget::setTabOrder(s.hierarchy,s.order);QWidget::setTabOrder(s.order,s.report);QWidget::setTabOrder(s.report,cost_toggle);
  QWidget::setTabOrder(cost_toggle,s.locate_button);QWidget::setTabOrder(s.locate_button,s.preview_conversion);
  QWidget::setTabOrder(s.preview_conversion,s.save_report);QWidget::setTabOrder(s.save_report,s.preview);
  QWidget::setTabOrder(s.preview,s.native_preview);QWidget::setTabOrder(s.native_preview,s.export_json);
}
void LottieExportWindow::resizeEvent(QResizeEvent* event) {
  QDialog::resizeEvent(event);if(state_->splitter)adapt_layout();
}
void LottieExportWindow::changeEvent(QEvent* event) {
  QDialog::changeEvent(event);
  if(event->type()!=QEvent::PaletteChange || theme_refresh_pending_)return;
  theme_refresh_pending_=true;
  QTimer::singleShot(0,this,[this] {
    theme_refresh_pending_=false;lottie_ui::refresh_theme(*this);
    if(state_->host)state_->host->theme(lottie_ui::viewer_theme());
  });
}
bool LottieExportWindow::eventFilter(QObject* watched,QEvent* event) {
  if(watched==state_->detail && event->type()==QEvent::Resize && state_->detail_actions)
    state_->detail_actions->setDirection(state_->detail->width()<445?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
  return QDialog::eventFilter(watched,event);
}
void LottieExportWindow::adapt_layout() {
  auto& s=*state_;const bool narrow=width()<900,wrapped=width()<1100;
  auto* quality_parent=narrow?s.detail_body:this;
  if(s.quality_summary->parentWidget()!=quality_parent) {
    s.quality_summary->parentWidget()->layout()->removeWidget(s.quality_summary);
    static_cast<QVBoxLayout*>(quality_parent->layout())->insertWidget(narrow?0:1,s.quality_summary);
    s.quality_summary->show();
  }
  s.hierarchy_header->setVisible(!narrow);
  s.search_layout->setDirection(narrow?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);s.search_layout->setStretch(0,narrow?1:0);
  s.heading_layout->removeWidget(s.profile);s.heading_layout->addWidget(s.profile,wrapped?1:0,wrapped?0:1,1,wrapped?2:1,Qt::AlignLeft);
  s.footer_layout->removeWidget(s.footer_actions);s.footer_layout->addWidget(s.footer_actions,narrow?1:0,narrow?0:1,1,narrow?2:1,Qt::AlignRight);
  s.summary_layout->setColumnStretch(5,narrow?0:1);
  for(int i=0;i<5;++i) { auto* cell=s.summary_cells[std::size_t(i)];s.summary_layout->removeWidget(cell);s.summary_layout->addWidget(cell,narrow?i/3:0,narrow?i%3:i); }
  s.summary_layout->removeWidget(s.analysis_state);s.summary_layout->addWidget(s.analysis_state,narrow?1:0,narrow?2:5);
  // Keep the laid-out wide panes as the restore intent, so compact navigation
  // returns the same proportions regardless of earlier window sizes.
  const auto sizes=s.splitter->sizes();
  if(!narrow && !s.compact && s.splitter->isVisible() && sizes.size()==3 && std::ranges::all_of(sizes,[](int size){return size>0;}))
    s.wide_sizes=sizes;
  if(narrow!=s.compact) {
    s.compact=narrow;
    s.compact_tabs->setVisible(narrow);
    if(!narrow) { for(int i=0;i<3;++i)s.splitter->widget(i)->show();s.splitter->setSizes(s.wide_sizes); }
  }
  if(narrow)for(int i=0;i<3;++i)s.splitter->widget(i)->setVisible(i==s.compact_tabs->currentIndex());
  s.detail_actions->setDirection(s.detail->width()<445?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
}
} // namespace vecto::ui::windows
