#include "lottie_export_widgets.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QSignalBlocker>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtWidgets/QTreeWidgetItemIterator>

namespace vecto::ui::windows::lottie_ui {
QString theme() {
  // Window-local composition; scrollbars and keyboard focus retain the shared shell treatment.
  return QStringLiteral(R"(
    QDialog#LottieExportWindow { background:#1B1C1B; }
    QLabel { background:transparent; border:0; color:#EBEBE8; }
    QDialog#LottieExportWindow QLabel[tone="muted"] { color:#AFB1AD; }
    QDialog#LottieExportWindow QLabel[heading="true"] { font-size:16px; font-weight:600; }
    QLabel#LottieArtboardTitle { font-size:20px; font-weight:600; }
    QLabel#LottieHeader { color:#B4B6B2; }
    QFrame[lottiePanel="true"], QFrame#LottieSummaryStrip {
      background:#20211F; border:1px solid #393B37; border-radius:6px;
    }
    QWidget[lottieTransparent="true"] { background:transparent; }
    QWidget[lottiePanelHeader="true"] { background:transparent; border:0; border-bottom:1px solid #393B37; }
    QLabel[lottieMetric="true"] { padding:5px 14px; border:0; border-right:1px solid #3A3C38; }
    QLabel[lottieProfile="true"] { background:#242522; border:1px solid #4A4C47; border-radius:5px; padding:10px 14px; }
    QDialog#LottieExportWindow QPushButton { background:#242522; border-color:#4A4C47; }
    QDialog#LottieExportWindow QPushButton:hover { background:#30322D; border-color:#62655E; }
    QDialog#LottieExportWindow QPushButton:focus { background:#393C35; }
    QDialog#LottieExportWindow QPushButton:disabled { background:#242522; color:#777A73; border-color:#353732; }
    QPushButton#LottieAnalyze { color:#FFB34D; border-color:#D99A43; font-weight:600; }
    QPushButton#LottieAnalyze:disabled { color:#8E7858; border-color:#66533A; }
    QPushButton#LottieExportJson:enabled { color:#FFB34D; border-color:#A97839; }
    QDialog#LottieExportWindow QLineEdit QToolButton { min-height:0; padding:0; border:0; background:transparent; }
    QTreeWidget#LottieHierarchy, QTreeWidget#LottieReport { background:transparent; border:0; border-radius:0; padding:0; outline:0; }
    QTreeWidget#LottieHierarchy::item, QTreeWidget#LottieReport::item { border:0; padding:0; }
    QTreeWidget#LottieHierarchy::item:selected, QTreeWidget#LottieReport::item:selected { background:#353025; }
    QTreeWidget#LottieHierarchy::branch { background:transparent; }
    QTreeWidget#LottieHierarchy::branch:selected { background:#353025; }
    QTreeWidget#LottieReport QHeaderView::section { background:#232420; border:0; border-bottom:1px solid #393B37; color:#C2C4BE; padding:6px 8px; }
    QTabBar#LottieOrder::tab, QTabBar#LottieCompactTabs::tab { background:transparent; color:#BFC1BB; border:0; border-bottom:3px solid transparent; padding:8px 12px; }
    QTabBar#LottieOrder::tab:selected, QTabBar#LottieCompactTabs::tab:selected { color:#FFB34D; border-bottom-color:#FFB34D; }
    QTabBar#LottieOrder::tab:focus, QTabBar#LottieCompactTabs::tab:focus { background:#343631; }
    QTabBar#LottieOrder::tab:hover, QTabBar#LottieCompactTabs::tab:hover { background:#2D2F29; }
    QScrollArea#LottieDetails { border:0; background:transparent; }
    QLabel#LottieDetailName { font-size:16px; font-weight:600; }
    QLabel#LottieDetailBadge { border:1px solid #5A5D55; border-radius:12px; padding:4px 10px; }
    QLabel#LottieAdvice { background:#2B281F; border:1px solid #625031; border-radius:5px; color:#FFC16C; padding:12px; }
    QFrame[lottieDivider="true"] { background:#3A3C37; border:0; min-height:1px; max-height:1px; }
    QWidget#LottieFooter { background:transparent; border:0; border-top:1px solid #363832; }
    QLabel#LottieEmpty { padding:16px; color:#C3C5BF; }
    QToolButton#LottieCostToggle { background:transparent; border:0; padding:4px 0; text-align:left; }
    QToolButton#LottieCostToggle:focus { background:#343631; }
  )");
}
QString status_text(application::LottieStatus status) {
  return QString::fromUtf8(application::lottie_status_name(status).data());
}
QString status_text(const application::LottieRow& row) {
  return row.excluded && row.status==application::LottieStatus::not_in_output?QStringLiteral("Excluded"):status_text(row.status);
}
application::LottieViewerTheme viewer_theme() {
  const auto color=[](const char* dark){return theme_color(QColor(dark)).name(QColor::HexRgb).toStdString();};
  application::LottieViewerTheme theme;
  for(const auto& option:ui_themes)if(option.theme==ui_theme())theme.name=option.id;
  theme.light=is_light_theme(ui_theme());
  // The export window's own Dark source palette (panels, header, buttons), translated alike.
  theme.window=color("#20211F");theme.panel=color("#232420");theme.control=color("#242522");theme.border=color("#4A4C47");
  theme.text=color("#EBEBE8");theme.muted=color("#AFB1AD");theme.accent=color("#FFB34D");theme.status=color("#FFB34D");
  return theme;
}
QColor status_color(application::LottieStatus status) {
  if(is_light_theme(ui_theme())) {
    const bool sky=ui_theme()==UiTheme::Sky;
    switch(status) {
      case application::LottieStatus::native:return QColor(sky?"#1E622E":"#267738");
      case application::LottieStatus::vector_conversion:return QColor(sky?"#8B3C1C":"#A84428");
      case application::LottieStatus::raster_fallback:return QColor(sky?"#5E3A9E":"#7440A6");
      case application::LottieStatus::blocked:return QColor(sky?"#A12A27":"#BE3E33");
      case application::LottieStatus::not_in_output:return QColor(sky?"#466682":"#62574C");
    }
  }
  switch(status) {
    case application::LottieStatus::native:return QColor("#82CD7D");
    case application::LottieStatus::vector_conversion:return QColor("#FFB34D");
    case application::LottieStatus::raster_fallback:return QColor("#C8A2FF");
    case application::LottieStatus::blocked:return QColor("#FF8075");
    case application::LottieStatus::not_in_output:return QColor("#A9ADA4");
  }
  return QColor("#A9ADA4");
}
QIcon status_icon(application::LottieStatus status,qreal dpr) {
  const auto color=status_color(status);
  if(status==application::LottieStatus::vector_conversion)
    return QIcon(ui_icon_pixmap(u"triangle-alert",{20,20},color.name().toLatin1(),dpr));
  if(status==application::LottieStatus::raster_fallback)
    return QIcon(ui_icon_pixmap(u"image",{20,20},color.name().toLatin1(),dpr));
  if(status==application::LottieStatus::not_in_output)
    return QIcon(ui_icon_pixmap(u"eye-closed",{20,20},color.name().toLatin1(),dpr));
  QPixmap image(QSize(qRound(20*dpr),qRound(20*dpr)));image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
  QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);p.setBrush(color);p.drawEllipse(QRectF(1,1,18,18));
  p.drawPixmap(QRect(4,4,12,12),ui_icon_pixmap(status==application::LottieStatus::native?u"check":u"x",{12,12},
      is_light_theme(ui_theme())?"#FFFFFF":"#20211F",dpr));
  return QIcon(image);
}
void set_status_label_color(QLabel& label,application::LottieStatus status,bool outline) {
  label.setProperty("lottieStatusColor",int(status));label.setProperty("lottieStatusOutline",outline);
  const auto color=status_color(status);
  // Already resolved for this theme; RGB syntax avoids remapping it as a Dark source color.
  const auto css=QStringLiteral("rgb(%1,%2,%3)").arg(color.red()).arg(color.green()).arg(color.blue());
  label.setStyleSheet((outline?QStringLiteral("color:%1;border-color:%1;"):QStringLiteral("color:%1;")).arg(css));
}
void set_status_label_icon(QLabel& label,application::LottieStatus status) {
  label.setProperty("lottieStatusIcon",int(status));
  label.setPixmap(status_icon(status,label.devicePixelRatioF()).pixmap(label.size()));
}
void refresh_theme(QWidget& window) {
  QHash<int,QIcon> icons;
  const auto icon_for=[&](application::LottieStatus status) {
    auto found=icons.find(int(status));
    if(found==icons.end())found=icons.insert(int(status),status_icon(status,window.devicePixelRatioF()));
    return found.value();
  };
  for(auto* label:window.findChildren<QLabel*>()) {
    const auto icon=label->property("lottieStatusIcon"),color=label->property("lottieStatusColor");
    if(icon.isValid())label->setPixmap(icon_for(static_cast<application::LottieStatus>(icon.toInt())).pixmap(label->size()));
    if(color.isValid())set_status_label_color(*label,static_cast<application::LottieStatus>(color.toInt()),
        label->property("lottieStatusOutline").toBool());
    const auto source=label->property("lottieSourceIcon");
    if(source.isValid())label->setPixmap(source.value<QIcon>().pixmap({36,36}));
  }
  for(auto* tree:window.findChildren<QTreeWidget*>()) {
    const QSignalBlocker blocked(tree);
    for(QTreeWidgetItemIterator item(tree);*item;++item) {
      const auto status=(*item)->data(0,status_role);
      if(status.isValid())(*item)->setData(0,status_icon_role,icon_for(static_cast<application::LottieStatus>(status.toInt())));
    }
    tree->viewport()->update();
  }
}
QIcon source_icon(const core::Document& document,const application::LottieRow& row,QSize size,qreal dpr) {
  QStringView name=u"layers";
  if(row.tag)name=u"paintbrush";
  else if(row.id=="overhead")name=u"logs";
  else if(row.id=="background")name=u"square";
  else if(document.find_group(row.source))name=u"folder-open";
  else if(document.find_text(row.source))name=u"type";
  else if(core::is_rectangle(document.find_primitive(row.source)))name=u"square";
  else if(document.find_bend(row.source) || document.find_path(row.source))name=u"spline";
  else if(document.find_generate_modifier(row.source) || document.find_point_generator(row.source))name=u"grid";
  else if(document.find_instance(row.source))name=u"copy";
  else if(document.find_blend(row.source))name=u"blend";
  else if(document.find_primitive(row.source))name=u"circle";
  return ui_icon(name,size,"#E2E4DC",dpr);
}
QString byte_text(std::size_t bytes) {
  if(bytes<1000)return QStringLiteral("%1 B").arg(qulonglong(bytes));
  if(bytes<1000000)return QStringLiteral("%1 KB").arg(double(bytes)/1000.,0,'f',1);
  return QStringLiteral("%1 MB").arg(double(bytes)/1000000.,0,'f',2);
}
std::size_t transfer_bytes(const application::LottieCandidate& candidate) {
  if(candidate.json.empty())return 0;
  // qCompress: 4-byte length + zlib stream (2-byte header, deflate, 4-byte Adler-32).
  // A gzip member frames the same deflate with a 10-byte header and 8-byte trailer.
  const auto zlib=qCompress(reinterpret_cast<const uchar*>(candidate.json.data()),qsizetype(candidate.json.size()),9);
  return std::size_t(zlib.size())-4-6+18+candidate.sidecar_bytes();
}
void Tree::drawBranches(QPainter* painter,const QRect& rect,const QModelIndex& index) const {
  painter->save();painter->setClipRect(rect);
  const bool selected=selectionModel()->isSelected(index);
  const auto background=theme_color(QColor(selected?"#353025":"#20211F"));painter->fillRect(rect,background);
  painter->setPen(theme_color(QColor("#41443C")));
  const auto has_following=[&](const QModelIndex& node) {
    for(int row=node.row()+1;row<model()->rowCount(node.parent());++row)if(!isRowHidden(row,node.parent()))return true;
    return false;
  };
  const int x=rect.right()-indentation()/2+1,y=rect.center().y();
  auto ancestor=index.parent();int ancestor_x=x-indentation();
  while(ancestor.isValid()) {
    if(has_following(ancestor))painter->drawLine(ancestor_x,rect.top(),ancestor_x,rect.bottom());
    ancestor=ancestor.parent();ancestor_x-=indentation();
  }
  if(index.parent().isValid()) {
    painter->drawLine(x,rect.top(),x,has_following(index)?rect.bottom():y);
    painter->drawLine(x,y,rect.right()-2,y);
  }
  if(model()->hasChildren(index)) {
    painter->fillRect(QRect(x-8,y-8,16,16),background);
    ui_icon(isExpanded(index)?u"chevron-down":u"chevron-right",{16,16},"#E0E3D9",devicePixelRatioF()).paint(painter,QRect(x-8,y-8,16,16));
  }
  painter->restore();
}
QSize RowDelegate::sizeHint(const QStyleOptionViewItem& option,const QModelIndex&) const {
  const int line=option.fontMetrics.height();
  return {hierarchy_?200:100,hierarchy_?std::max(24,line+8):std::max(44,2*line+12)};
}
void RowDelegate::paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const {
  painter->save();painter->setClipRect(option.rect);painter->setRenderHint(QPainter::Antialiasing);
  const bool selected=option.state.testFlag(QStyle::State_Selected);
  painter->fillRect(option.rect,theme_color(QColor(selected?"#353025":
      option.state.testFlag(QStyle::State_MouseOver)?"#292C26":"#20211F")));
  if(!hierarchy_) {
    painter->setPen(theme_color(QColor("#363832")));painter->drawLine(option.rect.bottomLeft(),option.rect.bottomRight());
    if(selected && index.column()==0)painter->fillRect(QRect(option.rect.left(),option.rect.top(),4,option.rect.height()),theme_color(QColor("#FFB34D")));
  }
  auto rect=option.rect.adjusted(hierarchy_?4:12,0,-12,0);QFont font=option.font;painter->setFont(font);
  painter->setPen(theme_color(QColor("#ECEDE8")));
  const auto first=index.siblingAtColumn(0);
  const auto status=static_cast<application::LottieStatus>(first.data(status_role).toInt());
  if(index.column()==0) {
    const int icon_size=hierarchy_?16:20;
    first.data(Qt::DecorationRole).value<QIcon>().paint(painter,QRect(rect.left(),rect.center().y()-icon_size/2,icon_size,icon_size));
    rect.setLeft(rect.left()+icon_size+(hierarchy_?10:16));
    if(hierarchy_) {
      first.data(status_icon_role).value<QIcon>().paint(painter,QRect(rect.right()-18,rect.center().y()-9,18,18));rect.setRight(rect.right()-28);
      painter->drawText(rect,Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data().toString(),Qt::ElideRight,rect.width()));
    } else {
      auto title_rect=rect;title_rect.setBottom(rect.center().y());
      painter->drawText(title_rect,Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data().toString(),Qt::ElideRight,rect.width()));
      painter->setPen(theme_color(QColor("#ACB0A5")));
      auto breadcrumb_rect=rect;breadcrumb_rect.setTop(rect.center().y()+1);
      painter->drawText(breadcrumb_rect,Qt::AlignVCenter,painter->fontMetrics().elidedText(first.data(breadcrumb_role).toString(),Qt::ElideRight,rect.width()));
    }
  } else if(index.column()==1) {
    first.data(status_icon_role).value<QIcon>().paint(painter,QRect(rect.left(),rect.center().y()-10,20,20));rect.setLeft(rect.left()+28);
    painter->setPen(status_color(status));
    painter->drawText(rect,Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data().toString(),Qt::ElideRight,rect.width()));
  } else if(index.column()==2) {
    const int text_width=76;
    painter->drawText(QRect(rect.left(),rect.top(),text_width,rect.height()),Qt::AlignVCenter,index.data().toString());
    const QRectF bar(rect.left()+text_width+5,rect.center().y()-4,std::max(0,rect.width()-text_width-5),8);
    const qreal bar_radius=ui_corner_radius(2,option.widget);
    painter->setPen(Qt::NoPen);painter->setBrush(theme_color(QColor("#32352E")));
    painter->drawRoundedRect(bar,bar_radius,bar_radius);
    const double fraction=first.data(size_fraction_role).toDouble();
    if(fraction>0) {
      auto amount=bar;amount.setWidth(std::max(2.,bar.width()*fraction));painter->setBrush(theme_color(QColor("#FFB34D")));
      painter->drawRoundedRect(amount,bar_radius,bar_radius);
    }
  } else painter->drawText(rect,Qt::AlignRight|Qt::AlignVCenter,index.data().toString());
  painter->restore();
}
} // namespace vecto::ui::windows::lottie_ui
