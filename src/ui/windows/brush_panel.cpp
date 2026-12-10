#include "brush_panel.hpp"
#include "brush_thumbnail_store.hpp"
#include "idle_prebuilder.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "paint_field_brush.hpp"
#include "ui_icons.hpp"
#include "attribute_help.hpp"
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <array>
#include <cmath>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QStyledItemDelegate>

namespace vecto::ui::windows {
namespace {
// Temporary brush tiles carry their index in the session's temporary brushes.
constexpr int kTemporaryRole=Qt::UserRole+1;
// Category heading rows carry their category name; they are not brushes.
constexpr int kCategoryRole=Qt::UserRole+2;
constexpr int kCategoryHeight=22;

bool is_category(const QListWidgetItem* item) {
  return item && item->data(kCategoryRole).isValid();
}

// A category heading is just its name, like the Swatches library sections:
// no tile, no divider.
class BrushTileDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
    if(!index.data(kCategoryRole).isValid()) {
      QStyledItemDelegate::paint(painter,option,index);
      return;
    }
    const auto rect=option.rect.adjusted(3,0,-3,-3);
    const auto text=option.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(),Qt::ElideRight,rect.width());
    painter->save();
    painter->setPen(theme_color(QColor(0x9A,0x9D,0x95),option.widget));
    painter->drawText(rect,Qt::AlignLeft|Qt::AlignBottom,text);
    painter->restore();
  }
};
// No Brush tiles carry their index in kNoBrushVariants.
constexpr int kNoBrushRole=Qt::UserRole+3;

// No Brush draws the plain default Stroke; on Paint Layers it is the round
// Paint brush. Each variant sets that brush's Hardness and Flow.
struct NoBrushVariant final {
  const char* name;
  double hardness;
  double flow;
};
constexpr std::array kNoBrushVariants{
    NoBrushVariant{"No Brush",.5,.25},
    NoBrushVariant{"No Brush Soft",0,.1},
    NoBrushVariant{"No Brush Firm",.75,.25},
    NoBrushVariant{"No Brush Hard",1,1},
};

// A round Paint brush stroke, dab by dab like the Paint tool: each dab fades
// over (1 - hardness) of its radius and deposits Flow over what is below.
QPixmap no_brush_thumbnail(const NoBrushVariant& variant,QSize size,qreal dpr) {
  QPixmap pixmap(size*dpr);
  pixmap.setDevicePixelRatio(dpr);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  const double w=size.width(),h=size.height();
  QPainterPath path(QPointF(w*.1,h*.6));
  path.cubicTo(QPointF(w*.36,h*.02),QPointF(w*.58,h*1.02),QPointF(w*.9,h*.4));
  const double radius=h*.17;
  // The library thumbnails' light ink (brush_preview.cpp).
  const QColor ink(235,237,236);
  QRadialGradient dab(QPointF(),radius);
  const double solid=std::clamp(variant.hardness,0.0,.999);
  constexpr int kSteps=8;
  for(int step=0;step<=kSteps;++step) {
    const double t=double(step)/kSteps;
    const double fade=1-t*t*(3-2*t);
    auto color=ink;
    color.setAlphaF(float(variant.flow*fade));
    dab.setColorAt(solid+(1-solid)*t,color);
  }
  auto core=ink;
  core.setAlphaF(float(variant.flow));
  dab.setColorAt(0,core);
  painter.setBrush(dab);
  const double length=path.length();
  const double spacing=std::max(1.0,radius*.15);
  for(double along=0;along<=length;along+=spacing) {
    const auto point=path.pointAtPercent(path.percentAtLength(along));
    painter.save();
    painter.translate(point);
    painter.drawEllipse(QPointF(),radius,radius);
    painter.restore();
  }
  return pixmap;
}

bool same_brush_settings(core::AppearanceEntry left,const core::AppearanceEntry& right) {
  left.id=right.id; return left==right;
}
bool matches_drawing_brush(core::AppearanceEntry preset,const core::AppearanceEntry& drawing) {
  core::activate_brush(preset);
  preset.id=drawing.id;
  preset.color=drawing.color;
  preset.brush_secondary_color=drawing.brush_secondary_color;
  preset.stroke_width=drawing.stroke_width;
  return preset==drawing;
}
}  // namespace

BrushPanel::BrushPanel(core::EditorServices& editor,Callbacks callbacks,QWidget* parent)
  : QWidget(parent),editor_(editor),callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("BrushesPanel"));
  const auto saved=QSettings().value(QStringLiteral("brushes/library")).toByteArray();
  if(!saved.isEmpty()) {
    const auto result=library_.load(std::string_view(saved.constData(),static_cast<std::size_t>(saved.size())));
    if(!result.ok)error(QString::fromStdString(result.message));
  }
  auto* layout=new QVBoxLayout(this); layout->setContentsMargins(6,4,6,4); layout->setSpacing(6);
  auto* search_row=new QHBoxLayout; search_row->setSpacing(4); layout->addLayout(search_row);
  search_=new QLineEdit(this); search_->setPlaceholderText(QStringLiteral("Search brushes…")); search_->setClearButtonEnabled(true);
  search_->setObjectName(QStringLiteral("BrushSearch")); search_->setAccessibleName(QStringLiteral("Search brushes")); search_row->addWidget(search_,1);
  auto* grid=tool(QStringLiteral("▦"),QStringLiteral("Grid view"),search_row);
  auto* list=tool(QStringLiteral("≡"),QStringLiteral("List view"),search_row);
  grid->setCheckable(true); list->setCheckable(true); grid->setChecked(true);
  connect(grid,&QToolButton::clicked,this,[this,grid,list] {grid_mode_=true; grid->setChecked(true); list->setChecked(false); layoutItems();});
  connect(list,&QToolButton::clicked,this,[this,grid,list] {grid_mode_=false; list->setChecked(true); grid->setChecked(false); layoutItems();});
  // Unsaved kept brushes stay out of the grid unless asked for; the count says they exist.
  temporary_=tool(QString(),QStringLiteral("Show temporary brushes: unsaved settings kept this session"),search_row);
  temporary_->setObjectName(QStringLiteral("BrushTemporaryFilter"));
  temporary_->setCheckable(true);
  temporary_->setChecked(QSettings().value(QStringLiteral("brushes/showTemporary"),false).toBool());
  connect(temporary_,&QToolButton::toggled,this,[this](bool show) {
    QSettings().setValue(QStringLiteral("brushes/showTemporary"),show); filter();
  });
  categories_=new QComboBox(this);
  categories_->setObjectName(QStringLiteral("BrushCategorySelector"));
  categories_->setAccessibleName(QStringLiteral("Jump to brush category"));
  bind_attribute_help(categories_,QStringLiteral("BrushCategorySelector"));
  connect(categories_,&QComboBox::activated,this,[this](int index) {
    jumpToCategory(categories_->itemData(index).toString());
  });
  layout->addWidget(categories_);
  items_=new QListWidget(this); items_->setObjectName(QStringLiteral("BrushPresetList"));
  items_->setAccessibleName(QStringLiteral("Brush presets; double click to edit settings"));
  items_->setMovement(QListView::Static); items_->setResizeMode(QListView::Adjust);
  items_->setSelectionMode(QAbstractItemView::SingleSelection); items_->setWordWrap(false);
  items_->setMouseTracking(true);
  items_->setItemDelegate(new BrushTileDelegate(items_));
  connect(items_->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{followCategoryScroll();});
  items_->setTextElideMode(Qt::ElideRight); items_->setSpacing(2); items_->setFrameShape(QFrame::NoFrame);
  items_->setStyleSheet(QStringLiteral("QListWidget{background:#22251f;border:0;outline:0;}QListWidget::item{background:#2b2e28;color:#d7dbd3;border:1px solid #363a32;border-radius:5px;padding:2px;}QListWidget::item:selected{background:#403b2e;border:1px solid #d6924e;}QListWidget::item:hover{background:#373b32;}")+standard_scrollbar_theme());
  layout->addWidget(items_,1);
  keep_width_=new QCheckBox(QStringLiteral("Keep Width"),this);
  keep_width_->setObjectName(QStringLiteral("BrushKeepWidth"));
  keep_width_->setToolTip(QStringLiteral("Keep each selected Stroke's width and width animation when applying or previewing a brush"));
  keep_width_->setChecked(QSettings().value(QStringLiteral("brushes/keepWidth"),true).toBool());
  connect(keep_width_,&QCheckBox::toggled,this,[this](bool keep) {
    cancelPreview(); QSettings().setValue(QStringLiteral("brushes/keepWidth"),keep);
  });
  auto* footer_scroll=new QScrollArea(this); footer_scroll->setWidgetResizable(true);
  footer_scroll->setFrameShape(QFrame::NoFrame);
  footer_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  footer_scroll->setFixedHeight(48);
  footer_scroll->setStyleSheet(standard_scrollbar_theme());
  auto* footer_widget=new QWidget(footer_scroll);
  auto* footer=new QHBoxLayout(footer_widget); footer->setContentsMargins(0,0,0,0); footer->setSpacing(6);
  footer_scroll->setWidget(footer_widget); layout->addWidget(footer_scroll);
  auto* add=new MenuButton(this); add->setText(QStringLiteral("+ Add"));
  add->setObjectName(QStringLiteral("BrushAdd"));
  add->setToolTip(QStringLiteral("Add or import brushes")); add->setAccessibleName(add->toolTip());
  footer->addWidget(add);
  auto* menu=new QMenu(add); add->setMenu(menu);
  menu->addAction(QStringLiteral("New Brush…"),this,[this]{newPreset();});
  menu->addAction(QStringLiteral("Save selected Stroke as preset…"),this,[this]{saveSelection();});
  menu->addSeparator();
  for(const auto& [family,label]:std::array{
      std::pair{core::BrushFamily::art,"Art Brush from Selection…"},
      std::pair{core::BrushFamily::pattern,"Pattern Brush from Selection…"},
      std::pair{core::BrushFamily::scatter,"Scatter Brush from Selection…"}})
    menu->addAction(QString::fromUtf8(label),this,[this,family]{captureArtwork(family);});
  menu->addSeparator();
  menu->addAction(QStringLiteral("Import Brush Library…"),this,[this]{importLibrary();});
  menu->addAction(QStringLiteral("Export Brush Library…"),this,[this]{exportLibrary();});
  duplicate_=tool(QStringLiteral("⧉ Duplicate"),QStringLiteral("Duplicate preset"),footer);
  remove_=tool(QStringLiteral("− Remove Preset"),QStringLiteral("Delete custom preset"),footer);
  footer->addWidget(keep_width_);
  footer->addStretch();
  settings_button_=tool(QStringLiteral("Settings…"),QStringLiteral("Open brush settings"),footer);
  connect(duplicate_,&QToolButton::clicked,this,[this]{
    if(const auto* preset=current())savePreset(QString::fromStdString(preset->name)+QStringLiteral(" Copy"),preset->stroke,false);
  });
  connect(remove_,&QToolButton::clicked,this,[this]{if(current_ && library_.remove(*current_)){current_.reset();persist();rebuild();}});
  connect(settings_button_,&QToolButton::clicked,this,[this]{openSettings();});
  connect(search_,&QLineEdit::textChanged,this,[this]{filter();});
  connect(items_,&QListWidget::itemClicked,this,[this](QListWidgetItem* item){selectPreset(item);});
  connect(items_,&QListWidget::itemDoubleClicked,this,[this](QListWidgetItem* item){
    if(!is_category(item))openSettings();
  });
  connect(items_,&QListWidget::itemActivated,this,[this](QListWidgetItem* item){
    if(is_category(item))return;
    if(!current_ || current_->text()!=item->data(Qt::UserRole).toString().toStdString())selectPreset(item);
    openSettings();
  });
  // Brush Settings is a large dialog: idle time after startup builds it ahead of first use.
  IdlePrebuilder::shared().enqueue(this,[this]{(void)settings();});
  rebuild();
  qApp->installEventFilter(this);
}

BrushPanel::~BrushPanel() { cancelPreview(false); }

BrushSettings& BrushPanel::settings() {
  if(!settings_)settings_=new BrushSettings(editor_,{
      .targets=[this]{return settings_library_only_ ? std::vector<core::AppearanceEntrySelection>{}:targets();},.changed=callbacks_.changed,.failed=callbacks_.failed,
      .save=[this](const QString& name,const core::AppearanceEntry& stroke){return savePreset(name,stroke,true);},
      .smoothing=callbacks_.smoothing,.set_smoothing=callbacks_.set_smoothing,
      .presets=[this]{return library_.presets();},.preview=callbacks_.preview,
      .kept=[this](const core::AppearanceEntry& stroke){keepTemporary(stroke);}},this);
  return *settings_;
}

void BrushPanel::refresh() {
  if(settings_ && settings_->isVisible())settings_->refresh();
  // Another control (such as the Pencil tool button) cleared the drawing brush.
  const bool drawing=editor_.pencil.drawing_brush().has_value();
  if(had_drawing_brush_ && !drawing && !(settings_ && settings_->isVisible()))showNoBrush();
  had_drawing_brush_=drawing;
  if(callbacks_.shelf_changed)callbacks_.shelf_changed();
}

const std::optional<core::AppearanceEntry>& BrushPanel::drawingBrush() const { return editor_.pencil.drawing_brush(); }

std::optional<core::Uuid> BrushPanel::drawingPreset() const {
  const auto& drawing=drawingBrush();
  if(!drawing)return core::Uuid{};
  if(const auto* preset=current();preset && matches_drawing_brush(preset->stroke,*drawing))return preset->id;
  for(const auto& preset:library_.presets())
    if(matches_drawing_brush(preset.stroke,*drawing))return preset.id;
  return std::nullopt;
}

void BrushPanel::selectBrush(const core::Uuid& id) {
  for(int i=0;i<items_->count();++i) {
    auto* item=items_->item(i);
    if(item->data(Qt::UserRole).toString().toStdString()!=id.text())continue;
    items_->setCurrentItem(item);
    selectPreset(item);
    return;
  }
}

std::optional<core::Uuid> BrushPanel::saveDrawingPreset() {
  if(const auto preset=drawingPreset())return preset;
  if(!drawingBrush())return std::nullopt;
  const auto stroke=*drawingBrush();
  const auto name=askName(QStringLiteral("Custom Brush"));
  if(name.isEmpty() || !savePreset(name,stroke,false))return std::nullopt;
  return current_;
}

void BrushPanel::showNoBrush() {
  current_.reset();
  // Mark the No Brush variant matching the Paint brush, else the first.
  int row=0;
  const auto& paint=paint_field_brush();
  for(int i=0;i<items_->count();++i) {
    const auto variant=items_->item(i)->data(kNoBrushRole);
    if(!variant.isValid())continue;
    const auto& values=kNoBrushVariants[std::size_t(variant.toInt())];
    if(std::abs(values.hardness-paint.hardness)<1e-6 && std::abs(values.flow-paint.flow)<1e-6) {
      row=i;
      break;
    }
  }
  if(items_->count()) {const QSignalBlocker block(items_); items_->setCurrentRow(row);}
  updateButtons();
}

void BrushPanel::updateButtons() {
  const auto* preset=current();
  remove_->setEnabled(preset && !preset->builtin);
  duplicate_->setEnabled(preset!=nullptr); settings_button_->setEnabled(preset!=nullptr);
}

void BrushPanel::resizeEvent(QResizeEvent* e) { QWidget::resizeEvent(e); layoutItems(); }

void BrushPanel::hideEvent(QHideEvent* e) { cancelPreview(); QWidget::hideEvent(e); }

bool BrushPanel::eventFilter(QObject* watched,QEvent* event) {
  if(watched==items_->viewport() && event->type()==QEvent::MouseMove) {
    const auto* mouse=static_cast<QMouseEvent*>(event);
    if(mouse->buttons()==Qt::NoButton)previewPreset(items_->itemAt(mouse->position().toPoint()));
  } else if((watched==items_->viewport() && event->type()==QEvent::Leave) ||
      event->type()==QEvent::MouseButtonPress || event->type()==QEvent::TabletPress ||
      event->type()==QEvent::Wheel || event->type()==QEvent::KeyPress ||
      event->type()==QEvent::ShortcutOverride || event->type()==QEvent::WindowDeactivate) {
    cancelPreview();
  }
  return QWidget::eventFilter(watched,event);
}

void BrushPanel::cancelPreview(bool notify) {
  if(!hovered_)return;
  hovered_.reset();
  (void)editor_.session.cancel_transaction();
  if(notify && callbacks_.preview)callbacks_.preview();
}

void BrushPanel::previewPreset(QListWidgetItem* item) {
  const auto id=item && !is_category(item) && !item->data(Qt::UserRole).toString().isEmpty() ?
      std::optional{core::Uuid{item->data(Qt::UserRole).toString().toStdString()}}:std::nullopt;
  if(id==hovered_)return;
  cancelPreview();
  if(!id || editor_.session.transaction_active() || !isVisible())return;
  const auto* preset=library_.find(*id);
  const auto explicit_targets=callbacks_.targets ? callbacks_.targets():std::vector<core::AppearanceEntrySelection>{};
  if(!preset || (explicit_targets.empty() && std::ranges::none_of(editor_.session.selection().ordered,
      [this](const auto& owner){return editor_.session.document().appearance.appearance_of(owner)!=nullptr;})))return;
  if(!editor_.session.begin_transaction("Preview Brush").ok)return;
  hovered_=id;
  if(!editor_.pencil.apply_brush(preset->stroke,explicit_targets,keep_width_->isChecked()).ok) {
    cancelPreview(); return;
  }
  if(callbacks_.preview)callbacks_.preview();
}

QToolButton* BrushPanel::tool(QString text,QString label,QHBoxLayout* row) {
  auto* button=new QToolButton(this); button->setText(std::move(text));
  button->setToolTip(label); button->setAccessibleName(std::move(label)); button->setMinimumHeight(26);
  row->addWidget(button); return button;
}

const core::BrushPreset* BrushPanel::current() const {return current_ ? library_.find(*current_):nullptr;}

std::vector<core::AppearanceEntrySelection> BrushPanel::targets() const {
  auto selected=callbacks_.targets ? callbacks_.targets():std::vector<core::AppearanceEntrySelection>{};
  return selected.empty() ? editor_.pencil.brush_targets():selected;
}

void BrushPanel::error(QString message) {if(callbacks_.failed)callbacks_.failed(std::move(message));}

void BrushPanel::persist() {
  const auto bytes=library_.encode();
  if(bytes.empty()){error(QStringLiteral("Unable to serialize brush library"));return;}
  QSettings settings; settings.setValue(QStringLiteral("brushes/library"),QByteArray(bytes.data(),static_cast<qsizetype>(bytes.size())));
  settings.sync(); if(settings.status()!=QSettings::NoError)error(QStringLiteral("Unable to save brush library settings"));
  core::AppearanceEntry plain_stroke; plain_stroke.kind=core::AppearanceEntryKind::stroke;
  std::vector<core::AppearanceEntry> strokes{plain_stroke};
  for(const auto& preset:library_.presets())strokes.push_back(preset.stroke);
  BrushThumbnailStore::shared().collect(std::move(strokes));
}

void BrushPanel::rebuild() {
  cancelPreview();
  const QSignalBlocker block(items_); items_->clear();
  const auto& presets=library_.presets();
  // Categories in library order; saved brushes appear under Custom.
  std::vector<std::string> categories;
  for(const auto& preset:presets)
    if(std::ranges::find(categories,preset.category)==categories.end())categories.push_back(preset.category);
  {
    const QSignalBlocker block_categories(categories_);
    categories_->clear();
    for(const auto& category:categories)
      categories_->addItem(QString::fromStdString(category),QString::fromStdString(category));
  }
  // The first tile, with an empty id, draws with the plain default Stroke.
  // `tiles` and `strokes` stay parallel for thumbnail delivery.
  core::AppearanceEntry plain_stroke; plain_stroke.kind=core::AppearanceEntryKind::stroke;
  std::vector<core::AppearanceEntry> strokes{plain_stroke};
  std::vector<QListWidgetItem*> tiles;
  const auto& temporary=editor_.pencil.temporary_brushes();
  for(const auto& brush:temporary)strokes.push_back(brush);
  // Tiles start blank and receive their stored thumbnails as they load.
  QPixmap blank(brush_thumbnail_logical_size(BrushThumbnailSize::panel)); blank.fill(Qt::transparent);
  const QIcon placeholder(blank);
  // No Brush tiles paint their own thumbnails; the plain Stroke's stored
  // thumbnail is still prepared for the Brush Settings selectors.
  tiles.push_back(nullptr);
  const auto tile_size=brush_thumbnail_logical_size(BrushThumbnailSize::panel);
  for(std::size_t index=0;index<kNoBrushVariants.size();++index) {
    const auto& variant=kNoBrushVariants[index];
    auto* item=new QListWidgetItem(ui_preview_icon(no_brush_thumbnail(variant,tile_size,devicePixelRatioF())),
        QString::fromUtf8(variant.name),items_);
    item->setData(Qt::UserRole,QString());
    item->setData(kNoBrushRole,int(index));
    item->setToolTip(QStringLiteral("%1\nHardness %2% · Flow %3%\nClick to draw with the default Stroke; Paint Layers use this Hardness and Flow")
        .arg(QString::fromUtf8(variant.name)).arg(std::lround(variant.hardness*100)).arg(std::lround(variant.flow*100)));
  }
  QListWidgetItem* active_temporary{};
  for(std::size_t index=0;index<temporary.size();++index) {
    auto* item=new QListWidgetItem(placeholder,QStringLiteral("Temporary %1").arg(index+1),items_);
    item->setData(Qt::UserRole,QStringLiteral("temporary"));
    item->setData(kTemporaryRole,int(index));
    item->setToolTip(QStringLiteral("Temporary brush: unsaved settings kept this session\nClick to apply · Save it from Brush Settings to keep it"));
    tiles.push_back(item);
    if(!current_ && editor_.pencil.drawing_brush() && same_brush_settings(temporary[index],*editor_.pencil.drawing_brush()))
      active_temporary=item;
  }
  temporary_->setText(QStringLiteral("Temporary (%1)").arg(temporary.size()));
  temporary_->setVisible(!temporary.empty());
  for(const auto& category:categories) {
    auto* heading=new QListWidgetItem(QString::fromStdString(category),items_);
    heading->setData(kCategoryRole,QString::fromStdString(category));
    heading->setFlags(Qt::NoItemFlags);
    for(const auto& preset:presets) {
      if(preset.category!=category)continue;
      auto* item=new QListWidgetItem(placeholder,QString::fromStdString(preset.name),items_);
      item->setData(Qt::UserRole,QString::fromStdString(preset.id.text()));
      item->setToolTip(QString::fromStdString(preset.name)+QStringLiteral("\nHover to preview · Click to apply · Double click for settings"));
      if(current_ && *current_==preset.id)items_->setCurrentItem(item);
      tiles.push_back(item);
      strokes.push_back(preset.stroke);
    }
  }
  if(active_temporary){items_->setCurrentItem(active_temporary);updateButtons();}
  else if(!current())showNoBrush(); else updateButtons();
  layoutItems(); filter();
  auto& store=BrushThumbnailStore::shared();
  store.request(strokes,BrushThumbnailSize::panel,devicePixelRatioF(),this,
      [this,generation=++thumbnail_generation_,tiles=std::move(tiles)](std::size_t index,const QPixmap& thumbnail) {
        if(generation==thumbnail_generation_ && index<tiles.size() && tiles[index])tiles[index]->setIcon(ui_preview_icon(thumbnail));
      });
  // Preset selectors in Brush Settings show the compact layout; store it now so
  // opening them never renders.
  store.prepare(std::move(strokes),BrushThumbnailSize::selector,devicePixelRatioF());
  if(callbacks_.shelf_changed)callbacks_.shelf_changed();
}

void BrushPanel::layoutItems() {
  if(!items_)return;
  cancelPreview();
  items_->setViewMode(grid_mode_ ? QListView::IconMode:QListView::ListMode);
  const int available=std::max(80,items_->viewport()->width()-16);
  const int columns=std::clamp(available/82,1,4),width=std::max(72,available/columns-4);
  // No fixed grid: a full-width category heading starts its own row.
  items_->setGridSize(QSize());
  items_->setIconSize(grid_mode_ ? QSize(width-8,50):QSize(100,44));
  items_->setFlow(grid_mode_ ? QListView::LeftToRight:QListView::TopToBottom);
  for(int i=0;i<items_->count();++i) {
    auto* item=items_->item(i);
    if(is_category(item))item->setSizeHint(QSize(available,kCategoryHeight));
    else item->setSizeHint(grid_mode_ ? QSize(width,80):QSize(available,50));
  }
  followCategoryScroll();
}

void BrushPanel::jumpToCategory(const QString& category) {
  for(int i=0;i<items_->count();++i) {
    auto* item=items_->item(i);
    if(!is_category(item) || item->data(kCategoryRole).toString()!=category)continue;
    if(!item->isHidden())items_->scrollToItem(item,QAbstractItemView::PositionAtTop);
    return;
  }
}

// The selector names the category at the top of the scrolled list.
void BrushPanel::followCategoryScroll() {
  if(!categories_ || !items_)return;
  QString current;
  for(int i=0;i<items_->count();++i) {
    const auto* item=items_->item(i);
    if(!is_category(item) || item->isHidden())continue;
    // At the top of the list the first visible category is current.
    if(!current.isEmpty() && items_->visualItemRect(item).top()>4)break;
    current=item->data(kCategoryRole).toString();
  }
  const int index=categories_->findData(current);
  if(index<0 || index==categories_->currentIndex())return;
  const QSignalBlocker block(categories_);
  categories_->setCurrentIndex(index);
}

void BrushPanel::filter() {
  cancelPreview();
  const auto query=search_->text().trimmed();
  // A heading shows while any brush below it matches the search.
  QListWidgetItem* heading{};
  bool heading_used{};
  const auto close_heading=[&] {
    if(heading)heading->setHidden(!heading_used);
  };
  for(int i=0;i<items_->count();++i) {
    auto* item=items_->item(i); const auto id=item->data(Qt::UserRole).toString();
    if(is_category(item)) {
      close_heading();
      heading=item;
      heading_used=false;
      continue;
    }
    if(item->data(kTemporaryRole).isValid()) {
      item->setHidden(!temporary_->isChecked() || !item->text().contains(query,Qt::CaseInsensitive));
      continue;
    }
    const auto* preset=id.isEmpty() ? nullptr:library_.find(core::Uuid{id.toStdString()});
    const bool visible=item->text().contains(query,Qt::CaseInsensitive) && (id.isEmpty() || preset);
    item->setHidden(!visible);
    heading_used|=visible;
  }
  close_heading();
  followCategoryScroll();
}

void BrushPanel::selectPreset(QListWidgetItem* item) {
  if(!item || is_category(item))return;
  cancelPreview();
  if(const auto temporary=item->data(kTemporaryRole);temporary.isValid()) {
    const auto& brushes=editor_.pencil.temporary_brushes();
    if(std::size_t(temporary.toInt())>=brushes.size())return;
    current_.reset();
    applyBrush(brushes[std::size_t(temporary.toInt())]);
    return;
  }
  if(item->data(Qt::UserRole).toString().isEmpty()) {
    // Leave the open brush settings first; they may hold unsaved edits.
    if(settings_ && settings_->isVisible() && !settings_->close()) {
      if(current_)for(int i=0;i<items_->count();++i)
        if(items_->item(i)->data(Qt::UserRole).toString().toStdString()==current_->text())items_->setCurrentRow(i);
      return;
    }
    const auto drawing=editor_.pencil.set_drawing_brush({});
    if(!drawing.ok){error(QString::fromStdString(drawing.message));return;}
    if(const auto variant=item->data(kNoBrushRole);variant.isValid()) {
      const auto& values=kNoBrushVariants[std::size_t(variant.toInt())];
      auto paint=paint_field_brush();
      paint.hardness=values.hardness;
      paint.flow=values.flow;
      set_paint_field_brush(paint);
    }
    showNoBrush();
    if(callbacks_.brush_selected)callbacks_.brush_selected(core::Uuid{});
    if(callbacks_.changed)callbacks_.changed();
    return;
  }
  current_=core::Uuid{item->data(Qt::UserRole).toString().toStdString()};
  const auto* preset=current(); if(!preset)return;
  applyBrush(preset->stroke);
}

void BrushPanel::applyBrush(core::AppearanceEntry brush) {
  auto drawing_stroke=brush;
  core::activate_brush(drawing_stroke);
  if(const auto selected=targets();!selected.empty()) {
    if(const auto* stroke=selected_brush_entry(editor_.session.displayed_document(),selected.front())) {
      drawing_stroke.color=stroke->color;drawing_stroke.brush_secondary_color=stroke->brush_secondary_color;
    }
  } else if(const auto& drawing=editor_.pencil.drawing_brush(); drawing) {
    drawing_stroke.color=drawing->color;drawing_stroke.brush_secondary_color=drawing->brush_secondary_color;
  }
  if(keep_width_->isChecked()) {
    if(editor_.pencil.drawing_brush())drawing_stroke.stroke_width=editor_.pencil.drawing_brush()->stroke_width;
    else if(const auto selected=targets(); !selected.empty()) {
      if(const auto* stroke=selected_brush_entry(editor_.session.displayed_document(),selected.front()))
        drawing_stroke.stroke_width=stroke->stroke_width;
    }
  }
  const auto drawing=editor_.pencil.set_drawing_brush(drawing_stroke);
  if(!drawing.ok){error(QString::fromStdString(drawing.message));return;}
  if(callbacks_.brush_selected)callbacks_.brush_selected(drawingPreset());
  // Like a raster brush preset, choosing one sets the Paint tool's size from the
  // preset (unless Keep Width) and full hardness and flow: presets are hard-edged
  // shapes with their own flow dynamics, so the session's soft airbrush defaults
  // would blur thin nibs and wash out artwork. The user can still adjust them.
  {
    auto paint=paint_field_brush();
    if(!keep_width_->isChecked())paint.radius=drawing_stroke.stroke_width/2;
    paint.hardness=1;paint.flow=1;
    set_paint_field_brush(paint);
  }
  if(!editor_.session.selection().ordered.empty() || !targets().empty()) {
    const auto result=editor_.pencil.apply_brush(brush,callbacks_.targets ? callbacks_.targets():std::vector<core::AppearanceEntrySelection>{},keep_width_->isChecked());
    if(!result.ok)error(QString::fromStdString(result.message));
  }
  updateButtons();
  if(settings_ && settings_->isVisible())openSettings();
  if(callbacks_.changed)callbacks_.changed();
}

bool BrushPanel::closeSettings() {
  return !settings_ || !settings_->isVisible() || settings_->close();
}

void BrushPanel::openSettings(bool library_only) {cancelPreview(); settings_library_only_=library_only; if(const auto* preset=current())settings().openPreset(*preset);}

bool BrushPanel::savePreset(const QString& name,const core::AppearanceEntry& stroke,bool replace) {
  const auto id=library_.save(name.toStdString(),stroke,replace ? current_:std::nullopt);
  if(id.text().empty()){error(QStringLiteral("Enter a preset name (the library holds up to 256 brushes)"));return false;}
  current_=id; editor_.pencil.remove_temporary_brush(stroke); persist(); rebuild();return true;
}

void BrushPanel::keepTemporary(const core::AppearanceEntry& stroke) {
  // Settings identical to a library preset are that preset, not a temporary brush.
  if(std::ranges::any_of(library_.presets(),[&](const auto& preset){return same_brush_settings(preset.stroke,stroke);}))return;
  editor_.pencil.keep_temporary_brush(stroke);
  rebuild();
}

QString BrushPanel::askName(QString initial) {
  return prompt_text(this,QStringLiteral("Save Brush Preset"),QStringLiteral("Preset name"),initial,QStringLiteral("Save")).value_or(QString{}).trimmed();
}

void BrushPanel::newPreset() {
  const auto name=askName(QStringLiteral("New Brush")); if(name.isEmpty())return;
  auto stroke=core::builtin_brush_presets()[1].stroke; savePreset(name,stroke,false); openSettings(true);
}

void BrushPanel::saveSelection() {
  const auto selected=targets();
  if(selected.empty()){error(QStringLiteral("Select a Stroke to save as a brush preset"));return;}
  const auto* entry=selected_brush_entry(editor_.session.displayed_document(),selected.front()); if(!entry)return;
  auto stroke=*entry; if(stroke.brush_family==core::BrushFamily::none)stroke.brush_family=core::BrushFamily::basic;
  const auto name=askName(QStringLiteral("Selected Stroke")); if(!name.isEmpty())savePreset(name,stroke,false);
}

void BrushPanel::captureArtwork(core::BrushFamily family) {
  std::vector<core::BrushArtShape> art;
  const auto captured=core::capture_brush_artwork(editor_,art);
  if(!captured.ok){error(QString::fromStdString(captured.message));return;}
  const auto name=askName(QStringLiteral("Artwork Brush")); if(name.isEmpty())return;
  auto stroke=core::builtin_brush_presets()[1].stroke; stroke.brush_family=family;
  stroke.brush_art=std::move(art); stroke.brush_spacing=1; stroke.brush_taper_start=stroke.brush_taper_end=0;
  stroke.brush_behavior.write().mappings[0].control=core::BrushControl::none;
  savePreset(name,stroke,false); openSettings(true);
}

void BrushPanel::importLibrary() {
  const auto path=run_file_browser(this,{.mode=FileBrowserMode::open,.title=QStringLiteral("Import Brush Library"),.filters=QStringLiteral("Vecto Brushes (*.vbrush)")});
  if(path.isEmpty())return; QFile file(path);
  if(!file.open(QIODevice::ReadOnly) || std::uint64_t(file.size())>core::kBrushLibraryFileLimit){
    error(QStringLiteral("Unable to read brush library (maximum %1 MB)").arg(core::kBrushLibraryFileLimit>>20));return;}
  const auto bytes=file.readAll(); const auto result=library_.load(std::string_view(bytes.constData(),static_cast<std::size_t>(bytes.size())),true);
  if(!result.ok){error(QString::fromStdString(result.message));return;} persist(); rebuild();
}

void BrushPanel::exportLibrary() {
  auto path=run_file_browser(this,{.mode=FileBrowserMode::save,.title=QStringLiteral("Export Brush Library"),.filters=QStringLiteral("Vecto Brushes (*.vbrush)"),.suggested_name=QStringLiteral("Brushes.vbrush")});
  if(path.isEmpty())return; if(!path.endsWith(QStringLiteral(".vbrush"),Qt::CaseInsensitive))path+=QStringLiteral(".vbrush");
  const auto bytes=library_.encode(); QSaveFile file(path);
  if(bytes.empty() || !file.open(QIODevice::WriteOnly) || file.write(bytes.data(),static_cast<qint64>(bytes.size()))!=static_cast<qint64>(bytes.size()) || !file.commit())
    error(QStringLiteral("Unable to export brush library"));
}

}  // namespace vecto::ui::windows
