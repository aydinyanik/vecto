#include "material_relationships.hpp"
#include "hierarchy_tree_style.hpp"
#include "hierarchy_mask_chips.hpp"
#include "ui_theme.hpp"
#include "ui_theme_store.hpp"
#include <QtCore/QtMath>
#include <QtGui/QPainterPath>
#include <algorithm>
#include "attribute_tooltips.hpp"

namespace vecto::ui::windows {
namespace {
QColor hierarchy_label_color(QColor canonical) {
  // Amber is a background/accent in Latte, not readable ink on its pale badges.
  if (ui_theme() == UiTheme::LatteAmber ||
      (ui_theme() == UiTheme::Custom && active_custom_ui_theme().base == UiTheme::LatteAmber)) {
    return theme_color(QColor("#CCCCCC"));
  }
  return theme_color(canonical);
}
}  // namespace

int hierarchy_control_x(int base, int depth) noexcept {
  return base + std::max(0, depth) * kHierarchyDepthIndent;
}

QRect hierarchy_add_button_rect(const QRect& row, int name_left, const QStringList& labels, int slot, QFont font) {
  font.setPixelSize(hierarchy_px(13)); // Same font as the hierarchy row delegate.
  const QFontMetrics metrics(font);
  const int padding=2*hierarchy_px(16);
  int left=name_left-hierarchy_px(6);
  for(int i=0;i<slot;++i)left+=metrics.horizontalAdvance(labels[i])+padding+hierarchy_px(8);
  return {left,row.top()+hierarchy_px(6),metrics.horizontalAdvance(labels[slot])+padding,
          row.height()-hierarchy_px(12)};
}
void paint_hierarchy_add_button(QPainter& painter, const QRect& button, const QString& label) {
  painter.setPen(QPen(theme_color(QColor("#50534D")), 1, Qt::SolidLine));
  painter.setBrush(theme_color(QColor("#20221F")));
  painter.drawRoundedRect(button, ui_corner_radius(hierarchy_px(5)), ui_corner_radius(hierarchy_px(5)));
  painter.setPen(theme_color(QColor("#B8B7B2")));
  painter.drawText(button, Qt::AlignCenter, label);
}

QRect hierarchy_tag_rect(const QRect& row, bool physics, bool has_physics,
                                int style_index, int style_count) {
  const int right = row.right() - hierarchy_px(34) - (!physics && has_physics ? hierarchy_px(65) : 0)
      - (physics ? 0 : std::max(0, style_count - style_index - 1) * hierarchy_px(56));
  const int width = physics ? hierarchy_px(56) : hierarchy_px(48);
  return QRect(right - width - hierarchy_px(2), row.center().y() - hierarchy_px(13), width, hierarchy_px(26));
}

QRect hierarchy_swatch_rect(const QRect& row, int depth) {
  const int size = hierarchy_px(26);
  return QRect(hierarchy_control_x(kHierarchySwatchLeft, depth),
               row.center().y() - size / 2, size, size);
}

QRect hierarchy_graph_rect(const QRect& row, bool physics, int styles) {
  return hierarchy_tag_rect(row, false, physics, 0, styles + 1);
}

QRect hierarchy_custom_controls_rect(const QRect& row, const QModelIndex& index) {
  const int tags = index.data(kHierarchyStyleTagsRole).toStringList().size() +
      (index.data(kHierarchyGraphsRole).toStringList().isEmpty() ? 0 : 1);
  return hierarchy_tag_rect(row, false, index.data(kHierarchyHasPhysicsRole).toBool(), 0, tags + 1);
}

HierarchyItemDelegate::HierarchyItemDelegate(QObject *parent)
  : QStyledItemDelegate(parent) {}

QSize HierarchyItemDelegate::sizeHint(const QStyleOptionViewItem &option,
               const QModelIndex &index) const {
auto size = QStyledItemDelegate::sizeHint(option, index);
if (index.data(kHierarchyCompactRole).toBool() && index.flags() == Qt::NoItemFlags) return size;
size.setHeight(kHierarchyRowHeight);
if (index.data(kHierarchyStyledRole).toBool())
size.setWidth(hierarchy_control_x(kHierarchyNameLeft, index.data(kHierarchyDepthRole).toInt()) +
hierarchy_px(122) + index.data(kHierarchyStyleTagsRole).toStringList().size() * hierarchy_px(56) +
(index.data(kHierarchyGraphsRole).toStringList().isEmpty() ? 0 : hierarchy_px(56)) +
(index.data(kHierarchyHasCustomControlsRole).toBool() ? hierarchy_px(56) : 0) +
(index.data(kHierarchyHasPhysicsRole).toBool() ? hierarchy_px(65) : 0));
return size;
}

bool HierarchyItemDelegate::helpEvent(QHelpEvent* event, QAbstractItemView* view,
               const QStyleOptionViewItem& option, const QModelIndex& index) {
  if(index.data(Qt::UserRole+1).toString()==QStringLiteral("particle-creation")) {
    const auto labels=index.data(Qt::UserRole+4).toStringList();
    for(int action=0;action<labels.size();++action)
      if(hierarchy_add_button_rect(option.rect,hierarchy_control_x(kHierarchyNameLeft,index.data(kHierarchyDepthRole).toInt()),labels,action,option.font).contains(event->pos())) {
        const auto id=QStringLiteral("ParticleHierarchy")+labels[action].mid(2);
        QToolTip::showText(event->globalPos(),attribute_tooltip(id),view);
        return true;
      }
    return false;
  }
  if (index.data(Qt::UserRole + 1).toString() == "material-tag" && !index.data(kHierarchyStyledRole).toBool() &&
      QRect(hierarchy_control_x(kHierarchyEnableLeft, index.data(kHierarchyDepthRole).toInt()) - hierarchy_px(4),
            option.rect.top(), hierarchy_px(26), option.rect.height()).contains(event->pos())) {
    QToolTip::showText(event->globalPos(), attribute_tooltip(QStringLiteral("surface_material_tag.*.enabled")), view);
    return true;
  }
  const int enable_x = hierarchy_control_x(kHierarchyEnableLeft, index.data(kHierarchyDepthRole).toInt());
  if (index.data(kHierarchyStyledRole).toBool() && !index.data(kHierarchyCompactRole).toBool() &&
      index.data(Qt::UserRole + 1).toString() != QStringLiteral("artboard") &&
      QRect(enable_x, option.rect.top(), hierarchy_px(18), option.rect.height()).contains(event->pos())) {
    QToolTip::showText(event->globalPos(), attribute_tooltip(QStringLiteral("node.enabled")), view);
    return true;
  }
  const int visibility_x = hierarchy_control_x(kHierarchyVisibilityLeft, index.data(kHierarchyDepthRole).toInt());
  if (index.data(kHierarchyStyledRole).toBool() && !index.data(kHierarchyCompactRole).toBool() &&
      index.data(Qt::UserRole + 1).toString() != QStringLiteral("artboard") &&
      QRect(visibility_x, option.rect.top(), hierarchy_px(18), option.rect.height()).contains(event->pos())) {
    QToolTip::showText(event->globalPos(), attribute_tooltip(QStringLiteral("node.visibility")), view);
    return true;
  }
  const auto styles = index.data(kHierarchyStyleTagsRole).toStringList();
  const auto tips = index.data(kHierarchyStyleTooltipsRole).toStringList();
  if (index.data(kHierarchyHasCustomControlsRole).toBool() &&
      hierarchy_custom_controls_rect(option.rect, index).contains(event->pos())) {
    QToolTip::showText(event->globalPos(), attribute_tooltip(QStringLiteral("custom.hierarchy_badge")), view);
    return true;
  }
  const auto graphs = index.data(kHierarchyGraphsRole).toStringList();
  if (!graphs.isEmpty() && hierarchy_graph_rect(option.rect, index.data(kHierarchyHasPhysicsRole).toBool(), styles.size()).contains(event->pos())) {
    QToolTip::showText(event->globalPos(), QStringLiteral("Nodes · %1 graph(s), evaluated top to bottom\n%2\nClick to show or hide the stack · Double-click to open the first graph")
        .arg(graphs.size()).arg(index.data(kHierarchyGraphNamesRole).toStringList().join(QStringLiteral(" → "))), view);
    return true;
  }
  for (int i = 0; i < styles.size(); ++i)
    if (hierarchy_tag_rect(option.rect, false, index.data(kHierarchyHasPhysicsRole).toBool(), i, styles.size())
        .contains(event->pos())) {
      QToolTip::showText(event->globalPos(), tips.value(i), view);
      return true;
    }
  return QStyledItemDelegate::helpEvent(event, view, option, index);
}

QWidget * HierarchyItemDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &,
                      const QModelIndex &index) const {
  if (!index.data(kHierarchyStyledRole).toBool()) return nullptr;
  auto *editor = new QLineEdit(parent);
  editor->setObjectName(QStringLiteral("objectManagerNameEditor"));
  editor->setFrame(true);
  return editor;
}

void HierarchyItemDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const {
  if (auto *line = qobject_cast<QLineEdit *>(editor)) {
    line->setText(index.data(kHierarchyNameRole).toString());
    line->selectAll();
  }
}

void HierarchyItemDelegate::setModelData(QWidget *editor, QAbstractItemModel *model,
                  const QModelIndex &index) const {
  if (index.data(kHierarchyFieldLayerRole).toBool()) {
    if (auto* line = qobject_cast<QLineEdit*>(editor)) model->setData(index, line->text(), Qt::EditRole);
    return;
  }
  // HierarchyTree commits through EditorCore::rename_object when the editor
  // closes; evaluated/display data is rebuilt from authoritative intent.
  editor->setProperty("vectoRenameCommitted", true);
}

void HierarchyItemDelegate::updateEditorGeometry(QWidget *editor,
                          const QStyleOptionViewItem &option,
                          const QModelIndex &index) const {
  const int depth = index.data(kHierarchyDepthRole).toInt();
  const bool layer = index.data(kHierarchyFieldLayerRole).toBool();
  const int left = hierarchy_control_x(layer ? kHierarchyDisclosureLeft + hierarchy_px(26) : kHierarchyNameLeft, depth) - hierarchy_px(4);
  const int right = option.rect.right() - (layer ? 104 : hierarchy_px(42));
  editor->setGeometry(left, option.rect.top() + hierarchy_px(5),
                      std::max(hierarchy_px(40), right - left), option.rect.height() - hierarchy_px(10));
}

void HierarchyItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
            const QModelIndex &index) const {
  if (index.data(kHierarchyCompactRole).toBool() && index.flags() == Qt::NoItemFlags) return;
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);

  const QRect viewport = option.widget ? option.widget->rect() : option.rect;
  const QRect row(viewport.left() + hierarchy_px(3), option.rect.top() + hierarchy_px(2),
                  std::max(0, viewport.width() - hierarchy_px(6)),
                  option.rect.height() - hierarchy_px(4));
  const bool selected = option.state.testFlag(QStyle::State_Selected);
  const auto material=index.data(kHierarchyMaterialRole).toString();
  const bool related=option.widget && !material.isEmpty() && material.toStdString()==hovered_material(*option.widget).text();
  const bool hovered = related || option.state.testFlag(QStyle::State_MouseOver);
  const bool dragged = index.data(kHierarchyDragSourceRole).toBool();
  if (dragged) painter->setOpacity(painter->opacity() * 0.22);
  if (selected) {
    painter->setPen(Qt::NoPen);
    painter->setBrush(theme_color(QColor("#443628")));
    painter->drawRoundedRect(row, ui_corner_radius(4, option.widget), ui_corner_radius(4, option.widget));
  } else if (hovered || option.state.testFlag(QStyle::State_HasFocus)) {
    painter->setPen(Qt::NoPen);
    painter->setBrush(neutral_theme_color(QColor(
        option.state.testFlag(QStyle::State_HasFocus) ? "#323539" : "#1F2326")));
    painter->drawRoundedRect(row, ui_corner_radius(hierarchy_px(6), option.widget), ui_corner_radius(hierarchy_px(6), option.widget));
  }

  const int depth = index.data(kHierarchyDepthRole).toInt();
  paintHierarchyLines(painter, option, index, depth);
  QFont row_font = option.font;
  row_font.setPixelSize(hierarchy_px(13));
  painter->setFont(row_font);

  if (index.data(kHierarchyCompactRole).toBool()) {
    paintCompactRow(painter, option, index, row, selected);
    painter->restore();
    return;
  }

  if (index.data(kHierarchyFieldLayerRole).toBool()) {
    const int disclosure = hierarchy_control_x(kHierarchyDisclosureLeft, depth);
    if (index.data(kHierarchyHasChildrenRole).toBool())
      paintIcon(painter, index.data(kHierarchyExpandedRole).toBool()
          ? QStringView(u"chevron-down") : QStringView(u"chevron-right"),
          QRect(disclosure, option.rect.center().y() - hierarchy_px(9), hierarchy_px(18), hierarchy_px(18)),
          theme_color(QColor(selected ? "#C7C1B8" : "#858984")), option.widget);
    const int name_left = disclosure + hierarchy_px(26);
    const QRect name(name_left, option.rect.top(), std::max(0, row.right() - name_left - 104), option.rect.height());
    painter->setPen(theme_color(QColor(selected ? "#EFE6DC" : "#B8B7B2")));
    painter->drawText(name, Qt::AlignVCenter | Qt::AlignLeft,
        painter->fontMetrics().elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, name.width()));
    painter->setPen(theme_color(QColor("#858984")));
    painter->drawText(QRect(row.right() - 69, option.rect.top(), 65, option.rect.height()),
        Qt::AlignVCenter | Qt::AlignRight, index.data(kHierarchyOperationRole).toString());
    painter->restore();
    if (dragged) paintDragSourceBorder(painter, row, depth);
    return;
  }

  if (!index.data(kHierarchyStyledRole).toBool()) {
    paintPlainRow(painter, option, index, row, selected);
    painter->restore();
    if (dragged) paintDragSourceBorder(painter, row, depth);
    return;
  }

  const QColor icon_color = theme_color(QColor(selected ? "#C7C1B8" : "#858984"));

  const int enable_x = hierarchy_control_x(kHierarchyEnableLeft, depth);
  const int visibility_x =
      hierarchy_control_x(kHierarchyVisibilityLeft, depth);
  const int disclosure_x =
      hierarchy_control_x(kHierarchyDisclosureLeft, depth);
  const int swatch_x = hierarchy_control_x(kHierarchySwatchLeft, depth);
  const int name_x = hierarchy_control_x(kHierarchyNameLeft, depth);
  const int icon_y = option.rect.center().y() - hierarchy_px(9);

  const QColor state_green = theme_color(QColor("#20E060"), option.widget);
  const QColor state_red = theme_color(QColor("#FF3838"), option.widget);
  const QColor muted_red("#C06560");
  const QColor state_grey = theme_color(QColor("#858984"));
  // Root artboards are navigation rows; state strokes only edit object rows.
  if (index.data(Qt::UserRole + 1).toString() != QStringLiteral("artboard")) {
    const bool enabled = index.data(kHierarchyEnabledRole).toBool();
    paintIcon(painter, enabled ? QStringView(u"check") : QStringView(u"x"),
              QRect(enable_x, icon_y, hierarchy_px(18), hierarchy_px(18)),
              enabled ? state_green : state_red, option.widget);

    const int visibility = index.data(kHierarchyVisibilityRole).toInt();
    const QStringView visibility_icon = visibility == 1 ? QStringView(u"eye")
                                        : visibility == 2
                                            ? QStringView(u"eye-closed")
                                            : QStringView(u"eye-dashed");
    const QColor visibility_color = visibility == 1   ? state_green
                                    : visibility == 2 ? state_red
                                                      : state_grey;
    paintIcon(painter, visibility_icon, QRect(visibility_x, icon_y, hierarchy_px(18), hierarchy_px(18)),
              visibility_color, option.widget);
  }

  if (index.data(kHierarchyHasChildrenRole).toBool()) {
    const bool expanded = index.data(kHierarchyExpandedRole).toBool();
    paintIcon(painter,
              expanded ? QStringView(u"chevron-down")
                       : QStringView(u"chevron-right"),
              QRect(disclosure_x, icon_y, hierarchy_px(18), hierarchy_px(18)), icon_color, option.widget);
  }

  const QRect swatch = hierarchy_swatch_rect(option.rect, depth);
  const QVariant swatch_value = index.data(kHierarchySwatchRole);
  const auto preview = thumbnail
      ? thumbnail(index, qCeil(swatch.height() * painter->device()->devicePixelRatioF())) : QPixmap{};
  if (index.data(Qt::UserRole + 1).toString() == QStringLiteral("layer-3d")) {
    const bool enabled = index.data(kHierarchyEnabledRole).toBool();
    paintIcon(painter, u"layers", swatch,
              enabled ? icon_color : theme_color(QColor("#555852")), option.widget);
  } else if (index.data(Qt::UserRole + 1).toString() == QStringLiteral("mask")) {
    const bool enabled = index.data(kHierarchyEnabledRole).toBool();
    paintIcon(painter, u"mask", swatch,
              enabled ? icon_color : theme_color(QColor("#555852")), option.widget);
  } else if (index.data(Qt::UserRole + 1).toString() == QStringLiteral("spline-3d")) {
    // A 3D Spline draws no artwork, so it has no thumbnail or swatch to show.
    paintIcon(painter, u"spline", swatch, icon_color, option.widget);
  } else if (index.data(Qt::UserRole + 1).toString() == QStringLiteral("motion-tracker")) {
    paintIcon(painter, u"crosshair", swatch, icon_color, option.widget);
  } else if (index.data(kHierarchyCharacterRole).toBool()) {
    paintIcon(painter, u"person-standing", swatch, icon_color, option.widget);
  } else if (!preview.isNull()) {
    QPainterPath frame;
    frame.addRoundedRect(swatch, ui_corner_radius(hierarchy_px(6), option.widget), ui_corner_radius(hierarchy_px(6), option.widget));
    painter->save();
    painter->setClipPath(frame, Qt::IntersectClip);
    painter->fillRect(swatch, theme_color(QColor("#20221F")));
    const QSize size = preview.size().scaled(swatch.size(), Qt::KeepAspectRatioByExpanding);
    const QRect target(swatch.x() + (swatch.width() - size.width()) / 2,
                       swatch.y() + (swatch.height() - size.height()) / 2, size.width(), size.height());
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawPixmap(target, preview);
    painter->restore();
    painter->setPen(QPen(theme_color(QColor("#747770")), 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(frame);
  } else if (swatch_value.canConvert<QColor>() &&
      swatch_value.value<QColor>().isValid()) {
    painter->setPen(QPen(theme_color(QColor("#747770")), 1));
    painter->setBrush(swatch_value.value<QColor>());
    painter->drawRoundedRect(swatch, ui_corner_radius(hierarchy_px(6), option.widget), ui_corner_radius(hierarchy_px(6), option.widget));
    painter->setPen(QPen(QColor(255, 255, 255, 35), 1));
    const qreal inner_radius = ui_corner_radius(hierarchy_px(4), option.widget);
    painter->drawRoundedRect(swatch.adjusted(hierarchy_px(2), hierarchy_px(2), -hierarchy_px(2), -hierarchy_px(2)),
                             inner_radius, inner_radius);
  } else {
    QPen empty_pen(theme_color(QColor("#555852")), 1);
    empty_pen.setStyle(Qt::DashLine);
    painter->setPen(empty_pen);
    painter->setBrush(theme_color(QColor("#20221F")));
    painter->drawRoundedRect(swatch, ui_corner_radius(hierarchy_px(6), option.widget), ui_corner_radius(hierarchy_px(6), option.widget));
  }

  const int lock_x = option.rect.right() - hierarchy_px(27);
  const bool locked = index.data(kHierarchyLocksRole).toUInt() != 0;
  if (locked)
    paintIcon(painter, u"lock",
              QRect(lock_x, icon_y, hierarchy_px(18), hierarchy_px(18)), muted_red,
              option.widget);

  int trailing_x = lock_x - hierarchy_px(7);
  if (index.data(kHierarchyHasCustomControlsRole).toBool()) {
    const auto badge = hierarchy_custom_controls_rect(option.rect, index);
    painter->setPen(QPen(theme_color(QColor("#4D514B")), 1));
    painter->setBrush(theme_color(QColor("#30332F")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(6), option.widget), ui_corner_radius(hierarchy_px(6), option.widget));
    QFont badge_font = option.font;
    badge_font.setPixelSize(hierarchy_px(11));
    badge_font.setBold(true);
    painter->setFont(badge_font);
    painter->setPen(theme_color(QColor("#D1D1D1")));
    painter->drawText(badge, Qt::AlignCenter, QStringLiteral("CTRL"));
    trailing_x = badge.left() - hierarchy_px(7);
  }
  const bool has_physics = index.data(kHierarchyHasPhysicsRole).toBool();
  const auto styles = index.data(kHierarchyStyleTagsRole).toStringList();
  const auto expanded_styles = index.data(kHierarchyExpandedStylesRole).toStringList();
  const auto disabled_styles = index.data(kHierarchyDisabledStylesRole).toStringList();
  for (int i = -1; i < styles.size(); ++i) {
    const bool physics = i < 0;
    if (physics && !has_physics) continue;
    const QRect badge = hierarchy_tag_rect(option.rect, physics, has_physics, i, styles.size());
    const bool focused = physics
        ? index.data(kHierarchyFocusedTagRole).toInt() == static_cast<int>(HierarchyTagFocus::physics)
        : index.data(kHierarchyFocusedStyleRole).toString() == styles[i];
    painter->setPen(QPen(theme_color(QColor(focused ? "#E39B53" : "#4D514B")), 1));
    painter->setBrush(theme_color(QColor(focused ? "#A95C24" : "#30332F")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(6), option.widget), ui_corner_radius(hierarchy_px(6), option.widget));
    QFont badge_font = option.font;
    badge_font.setPixelSize(hierarchy_px(11));
    badge_font.setBold(true);
    painter->setFont(badge_font);
    const QColor label_color = hierarchy_label_color(focused ? QColor("#FFF0DD")
        : (physics ? !index.data(kHierarchyPhysicsEnabledRole).toBool() : disabled_styles.contains(styles[i]))
            ? QColor("#858984") : QColor("#D1C9AD"));
    painter->setPen(label_color);
    painter->drawText(physics ? badge : badge.adjusted(0, 0, -hierarchy_px(13), 0), Qt::AlignCenter,
                      physics ? (index.data(kHierarchyPhysicsLabelRole).toString().isEmpty()
                          ? QStringLiteral("Physics") : index.data(kHierarchyPhysicsLabelRole).toString())
                          : QStringLiteral("FX"));
    if (!physics) paintIcon(painter,
        expanded_styles.contains(styles[i]) && index.data(kHierarchyExpandedRole).toBool()
            ? QStringView(u"chevron-down") : QStringView(u"chevron-right"),
        QRect(badge.right() - hierarchy_px(14), badge.top() + (badge.height() - hierarchy_px(12)) / 2,
              hierarchy_px(12), hierarchy_px(12)), label_color, option.widget);
    trailing_x = std::min(trailing_x, badge.left() - hierarchy_px(7));
  }
  const auto graphs = index.data(kHierarchyGraphsRole).toStringList();
  if (!graphs.isEmpty()) {
    const auto badge = hierarchy_graph_rect(option.rect, has_physics, styles.size());
    const bool focused = graphs.contains(index.data(kHierarchyFocusedGraphRole).toString());
    const bool all_disabled = index.data(kHierarchyDisabledGraphsRole).toStringList().size() == graphs.size();
    painter->setPen(QPen(theme_color(QColor(focused ? "#E39B53" : "#46675E")), 1));
    painter->setBrush(theme_color(QColor(focused ? "#A95C24" : "#243C33")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(6), option.widget),
                             ui_corner_radius(hierarchy_px(6), option.widget));
    // The mint glyph is saturated, so theme_color would keep it as a status colour while the face follows the theme
    // (pale in Light and Sky, mid grey in Slate: it nearly vanished). Outside Dark it maps by lightness with the face
    // (neutral_theme_color), as the graph rows' glyph does.
    const QColor glyph(focused ? "#FFF0DD" : all_disabled ? "#858984" : "#B4DDD1");
    const QColor label = ui_theme() == UiTheme::Dark ? glyph : neutral_theme_color(glyph);
    paintIcon(painter, QStringView(u"sparkles"),
        QRect(badge.left() + hierarchy_px(7), badge.top() + (badge.height() - hierarchy_px(16)) / 2, hierarchy_px(16), hierarchy_px(16)),
        label, option.widget);
    paintIcon(painter,
        index.data(kHierarchyExpandedStylesRole).toStringList().contains(hierarchy_node_rows_key(index.data(Qt::UserRole).toString())) &&
            index.data(kHierarchyExpandedRole).toBool() ? QStringView(u"chevron-down") : QStringView(u"chevron-right"),
        QRect(badge.right() - hierarchy_px(14), badge.top() + (badge.height() - hierarchy_px(12)) / 2, hierarchy_px(12), hierarchy_px(12)),
        label, option.widget);
    trailing_x = std::min(trailing_x, badge.left() - hierarchy_px(7));
  }
  if (index.data(kHierarchyActiveArtboardRole).toBool()) {
    const QRect badge(trailing_x - hierarchy_px(48), option.rect.center().y() - hierarchy_px(10), hierarchy_px(46), hierarchy_px(20));
    painter->setPen(QPen(theme_color(QColor("#7B5A39")), 1));
    painter->setBrush(theme_color(QColor("#33291F")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(5), option.widget), ui_corner_radius(hierarchy_px(5), option.widget));
    QFont active_font = option.font;
    active_font.setPixelSize(hierarchy_px(9));
    active_font.setBold(true);
    painter->setFont(active_font);
    painter->setPen(hierarchy_label_color(QColor("#D9A36E")));
    painter->drawText(badge, Qt::AlignCenter, QStringLiteral("ACTIVE"));
    trailing_x = badge.left() - hierarchy_px(7);
  }

  QFont name_font = option.font;
  name_font.setPixelSize(hierarchy_px(13));
  if (depth == 0)
    name_font.setWeight(QFont::DemiBold);
  painter->setFont(name_font);
  painter->setPen(theme_color(QColor(selected ? "#F0E7DD" : "#D1CDC6")));
  if (const auto target = index.data(kHierarchyMaskTargetRole).toString(); !target.isEmpty()) {
    QFont pill_font = option.font;
    pill_font.setPixelSize(hierarchy_px(11));
    pill_font.setBold(true);
    const int pill_width = QFontMetrics(pill_font).horizontalAdvance(target) + hierarchy_px(14);
    const QRect pill(trailing_x - pill_width, option.rect.center().y() - hierarchy_px(9), pill_width, hierarchy_px(18));
    painter->setPen(QPen(theme_color(QColor("#4D514B")), 1));
    painter->setBrush(theme_color(QColor("#30332F")));
    painter->drawRoundedRect(pill, ui_corner_radius(hierarchy_px(9), option.widget), ui_corner_radius(hierarchy_px(9), option.widget));
    painter->setFont(pill_font);
    painter->setPen(hierarchy_label_color(QColor("#E39B53")));
    painter->drawText(pill, Qt::AlignCenter, target);
    trailing_x = pill.left() - hierarchy_px(6);
    painter->setFont(name_font);
    painter->setPen(theme_color(QColor(selected ? "#F0E7DD" : "#D1CDC6")));
  }
  // A linked Mask shows the chain link after its name, as linked colors do.
  const bool linked = index.data(kHierarchyMaskLinkedRole).toBool();
  const bool fill_reference = index.data(kHierarchyFillReferenceRole).toBool();
  const int link_width = (linked ? hierarchy_px(22) : 0) + (fill_reference ? hierarchy_px(22) : 0);
  const QRect name_rect(name_x, option.rect.top(),
                        std::max(0, trailing_x - name_x - link_width),
                        option.rect.height());
  const QString name = (index.data(kHierarchyWarningRole).toBool()?QStringLiteral("⚠ "):QString{}) + index.data(kHierarchyNameRole).toString();
  const QString elided = painter->fontMetrics().elidedText(
      name, Qt::ElideRight, name_rect.width());
  painter->drawText(name_rect, Qt::AlignVCenter | Qt::AlignLeft, elided);
  int badge_x = name_x + painter->fontMetrics().horizontalAdvance(elided) + hierarchy_px(6);
  if (linked) {
    paintIcon(painter, u"link", QRect(badge_x, option.rect.center().y() - hierarchy_px(8), hierarchy_px(16), hierarchy_px(16)),
        hierarchy_label_color(QColor("#D6924E")), option.widget);
    badge_x += hierarchy_px(22);
  }
  // Fill Reference line art bounds Fill tool regions (docs/features/fill.md).
  if (fill_reference)
    paintIcon(painter, u"droplet", QRect(badge_x, option.rect.center().y() - hierarchy_px(8), hierarchy_px(16), hierarchy_px(16)),
        theme_color(QColor("#5FB7D9")), option.widget);

  painter->restore();
  if (dragged) paintDragSourceBorder(painter, row, depth);
}

void HierarchyItemDelegate::paintDragSourceBorder(QPainter *painter, QRect row, int depth) {
  row.setLeft(hierarchy_control_x(kHierarchyEnableLeft, depth) - hierarchy_px(4));
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  painter->setPen(QPen(theme_color(QColor("#858984")), 1, Qt::DashLine));
  painter->setBrush(Qt::NoBrush);
  painter->drawRoundedRect(row, ui_corner_radius(hierarchy_px(6)), ui_corner_radius(hierarchy_px(6)));
  painter->restore();
}

void HierarchyItemDelegate::paintIcon(QPainter *painter, QStringView name,
                      const QRect &target, QColor color,
                      const QWidget *widget) {
  const qreal dpr = widget ? widget->devicePixelRatioF() : 1.0;
  const QString cache_key = QStringLiteral("vecto.hierarchy.%1.%2x%3.%4.%5")
                                .arg(name.toString())
                                .arg(target.width())
                                .arg(target.height())
                                .arg(color.name())
                                .arg(qRound(dpr * 100.0));
  QPixmap pixmap;
  if (!QPixmapCache::find(cache_key, &pixmap)) {
    pixmap =
        ui_icon_pixmap(name, target.size(), color.name().toLatin1(), dpr);
    QPixmapCache::insert(cache_key, pixmap);
  }
  painter->drawPixmap(target, pixmap);
}

void HierarchyItemDelegate::paintPlainRow(QPainter *painter,
                          const QStyleOptionViewItem &option,
                          const QModelIndex &index, const QRect &row,
                          bool selected) const {
  const int depth = index.data(kHierarchyDepthRole).toInt();
  int x = hierarchy_control_x(kHierarchyNameLeft, depth);
  if (hierarchy_tag_toggle(index)) {
    const bool enabled = hierarchy_tag_enabled(index);
    paintIcon(painter, enabled ? QStringView(u"check") : QStringView(u"x"),
              QRect(hierarchy_control_x(kHierarchyEnableLeft, depth), option.rect.center().y() - hierarchy_px(9),
                    hierarchy_px(18), hierarchy_px(18)),
              QColor(enabled ? "#65AA72" : "#C06560"), option.widget);
  }
  if (index.data(kHierarchyHasChildrenRole).toBool()) {
    paintIcon(painter,
              index.data(kHierarchyExpandedRole).toBool()
                  ? QStringView(u"chevron-down")
                  : QStringView(u"chevron-right"),
              QRect(hierarchy_control_x(kHierarchyDisclosureLeft, depth),
                     option.rect.center().y() - hierarchy_px(9), hierarchy_px(18), hierarchy_px(18)),
              theme_color(QColor("#7F837E")), option.widget);
  }
  if (index.data(Qt::UserRole + 1).toString() == QStringLiteral("point-selection-tag") ||
      index.data(Qt::UserRole + 1).toString() == QStringLiteral("selection-set-output") ||
      index.data(Qt::UserRole + 1).toString() == QStringLiteral("member-selection-set")) {
    paintIcon(painter, QStringView(u"scan"),
        QRect(x - hierarchy_px(28), option.rect.center().y() - hierarchy_px(9), hierarchy_px(18), hierarchy_px(18)),
        QColor(selected ? "#F0AD70" : "#5DDBEC"), option.widget);
  }
  if(index.data(Qt::UserRole+1).toString()==QStringLiteral("particle-creation")) {
    const auto labels=index.data(Qt::UserRole+4).toStringList();
    for(int action=0;action<labels.size();++action)
      paint_hierarchy_add_button(*painter,hierarchy_add_button_rect(option.rect,x,labels,action,option.font),labels[action]);
    return;
  }
  if (const auto kind = index.data(Qt::UserRole + 1).toString();
      kind == QStringLiteral("appearance-effect") || kind == QStringLiteral("audio-fx-effect") || kind == QStringLiteral("audio-fx-tag")) {
    if (kind == QStringLiteral("audio-fx-tag")) x += hierarchy_px(28);
    const QRect badge(x - hierarchy_px(30), option.rect.center().y() - hierarchy_px(11), hierarchy_px(22), hierarchy_px(22));
    painter->setPen(QPen(theme_color(QColor("#4D514B")), 1));
    painter->setBrush(theme_color(QColor("#282B27")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(4), option.widget), ui_corner_radius(hierarchy_px(4), option.widget));
    painter->setPen(theme_color(QColor("#B8B7B2")));
    painter->drawText(badge, Qt::AlignCenter, kind == QStringLiteral("appearance-effect") && fx_preview_badge
        ? fx_preview_badge(index) : QStringLiteral("fx"));
    painter->setPen(hierarchy_label_color(!index.data(kHierarchyEnabledRole).toBool() ? QColor("#858984")
        : selected ? QColor("#E5AF74") : QColor("#D1CDC6")));
    const auto chips = index.data(kHierarchyMaskChipsRole).toList();
    const QRect text(x, option.rect.top(),
        std::max(0, row.right() - x - hierarchy_px(12) - hierarchy_mask_chips_width(chips.size())), option.rect.height());
    paintStruckName(painter, index, text);
    paintMaskChips(painter, row, chips, selected);
    return;
  }
  if (const auto kind = index.data(Qt::UserRole + 1).toString();
      (kind == QStringLiteral("constraint-tag") || kind == QStringLiteral("material-tag"))) {
    const int label_x = x;
    const QRect badge(label_x - hierarchy_px(30), option.rect.center().y() - hierarchy_px(11), hierarchy_px(22), hierarchy_px(22));
    // Chrome tones below theme_color's semantic-saturation cut (0.3), so every theme maps the badge to its
    // own palette like the graph badge (a saturated navy stayed dark under the dark glyph in light themes).
    painter->setPen(QPen(theme_color(QColor("#4B5F86")), 1));
    painter->setBrush(theme_color(QColor("#29314A")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(4), option.widget), ui_corner_radius(hierarchy_px(4), option.widget));
    const bool enabled = index.data(kHierarchyEnabledRole).toBool();
    // The row names its kind's glyph (hierarchy_model_rows.cpp).
    const auto glyph = index.data(Qt::UserRole + 3).toString();
    paintIcon(painter, glyph,
        badge.adjusted(hierarchy_px(3), hierarchy_px(3), -hierarchy_px(3), -hierarchy_px(3)),
        neutral_theme_color(QColor(enabled ? "#BCCDF0" : "#858984")), option.widget);
    painter->setPen(hierarchy_label_color(!enabled ? QColor("#858984") : selected ? QColor("#E5AF74") : QColor("#D1CDC6")));
    const QRect text(label_x, option.rect.top(), std::max(0, row.right() - label_x - hierarchy_px(12)), option.rect.height());
    painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
        painter->fontMetrics().elidedText(index.data(kHierarchyNameRole).toString(), Qt::ElideRight, text.width()));
    return;
  }
  if (index.data(Qt::UserRole + 1).toString() == QStringLiteral("node-graph")) {
    const QRect badge(x - hierarchy_px(30), option.rect.center().y() - hierarchy_px(11), hierarchy_px(22), hierarchy_px(22));
    painter->setPen(QPen(theme_color(QColor("#46675E")), 1));
    painter->setBrush(theme_color(QColor("#243C33")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(4), option.widget), ui_corner_radius(hierarchy_px(4), option.widget));
    const bool enabled = index.data(kHierarchyEnabledRole).toBool();
    // Preset graphs carry the sparkles glyph; user-built graphs the node glyph.
    paintIcon(painter, index.data(Qt::UserRole + 3).toBool() ? QStringView(u"sparkles") : QStringView(u"workflow"),
        badge.adjusted(hierarchy_px(3), hierarchy_px(3), -hierarchy_px(3), -hierarchy_px(3)),
        neutral_theme_color(QColor(enabled ? "#B4DDD1" : "#858984")), option.widget);
    painter->setPen(hierarchy_label_color(!enabled ? QColor("#858984") : selected ? QColor("#E5AF74") : QColor("#D1CDC6")));
    const QRect text(x, option.rect.top(), std::max(0, row.right() - x - hierarchy_px(12)), option.rect.height());
    painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
        painter->fontMetrics().elidedText(index.data(kHierarchyNameRole).toString(), Qt::ElideRight, text.width()));
    return;
  }
  if (const auto kind = index.data(Qt::UserRole + 1).toString();
      kind == QStringLiteral("appearance-add-effect") || kind == QStringLiteral("repeat-add-step") ||
      kind == QStringLiteral("fx-add-step") || kind == QStringLiteral("audio-fx-add-effect")) {
    const auto label=kind.endsWith("add-effect") ? QStringLiteral("+ Effect") : QStringLiteral("+ Step");
    paint_hierarchy_add_button(*painter, hierarchy_add_button_rect(option.rect,x,{label},0,option.font),label);
    return;
  }
  painter->setPen(theme_color(selected ? QColor("#EFE6DC") : QColor("#B8B7B2")));
  const auto chips = index.data(kHierarchyMaskChipsRole).toList();
  const QRect text_rect(x, option.rect.top(),
                        std::max(0, row.right() - x - hierarchy_px(12) - hierarchy_mask_chips_width(chips.size())),
                        option.rect.height());
  painter->drawText(text_rect, Qt::AlignVCenter | Qt::AlignLeft,
                    painter->fontMetrics().elidedText(
                        index.data(Qt::DisplayRole).toString(),
                        Qt::ElideRight, text_rect.width()));
  paintMaskChips(painter, row, chips, selected);
}

void HierarchyItemDelegate::paintMaskChips(QPainter* painter, const QRect& row, const QVariantList& chips,
                                           bool selected) const {
  if (chips.isEmpty()) return;
  const int device = int(hierarchy_px(20) * (painter->device() ? painter->device()->devicePixelRatioF() : 1.0));
  paint_hierarchy_mask_chips(*painter, row, chips, selected, [&](const QString& source) {
    return source_thumbnail ? source_thumbnail(source, device) : QPixmap{};
  });
}

// The row name, struck through for FX a repeating FX Group skips (kHierarchyStruckRole).
void HierarchyItemDelegate::paintStruckName(QPainter* painter, const QModelIndex& index, const QRect& rect) {
  painter->save();
  if (index.data(kHierarchyStruckRole).toBool()) {
    auto font = painter->font(); font.setStrikeOut(true); painter->setFont(font);
    painter->setPen(theme_color(QColor("#858984")));
  }
  painter->drawText(rect, Qt::AlignVCenter | Qt::AlignLeft,
      painter->fontMetrics().elidedText(index.data(kHierarchyNameRole).toString(), Qt::ElideRight, rect.width()));
  painter->restore();
}

void HierarchyItemDelegate::paintCompactRow(QPainter* painter,
    const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& row,
    bool selected) const {
  const int x = hierarchy_control_x(kHierarchyCompactNameLeft, index.data(kHierarchyDepthRole).toInt());
  const bool enabled = !index.data(kHierarchyEnabledRole).isValid() || index.data(kHierarchyEnabledRole).toBool();
  const QColor foreground = hierarchy_label_color(QColor(!enabled ? "#858984" : selected ? "#E5AF74" : "#D1CDC6"));
  const QRect badge(x - hierarchy_px(30), option.rect.center().y() - hierarchy_px(11),
                    hierarchy_px(22), hierarchy_px(22));
  const auto icon = index.data(kHierarchyCompactIconRole).toString();
  if (icon == QStringLiteral("fx")) {
    painter->setPen(QPen(theme_color(QColor("#4D514B")), 1));
    painter->setBrush(theme_color(QColor("#282B27")));
    painter->drawRoundedRect(badge, ui_corner_radius(hierarchy_px(4), option.widget), ui_corner_radius(hierarchy_px(4), option.widget));
    painter->setPen(foreground);
    painter->drawText(badge, Qt::AlignCenter, icon);
  } else if (!icon.isEmpty()) {
    paintIcon(painter, icon, badge, foreground, option.widget);
  }
  const auto chips = index.data(kHierarchyMaskChipsRole).toList();
  const QRect chip_row = row.adjusted(0, 0, -index.data(kHierarchyTrailingSpaceRole).toInt(), 0);
  paintMaskChips(painter, chip_row, chips, selected);
  const int right = row.right() - hierarchy_px(12) - index.data(kHierarchyTrailingSpaceRole).toInt() -
      hierarchy_mask_chips_width(chips.size());
  const auto detail = index.data(kHierarchyDetailRole).toString();
  const int available = std::max(0, right - x);
  const int detail_width = detail.isEmpty() ? 0 :
      std::min(available / 3, painter->fontMetrics().horizontalAdvance(detail));
  const QRect name(x, option.rect.top(),
      std::max(0, available - detail_width - (detail_width ? hierarchy_px(12) : 0)), option.rect.height());
  painter->setPen(foreground);
  paintStruckName(painter, index, name);
  if (detail_width) {
    painter->setPen(theme_color(QColor("#858984")));
    painter->drawText(QRect(right - detail_width, option.rect.top(), detail_width, option.rect.height()),
        Qt::AlignVCenter | Qt::AlignRight,
        painter->fontMetrics().elidedText(detail, Qt::ElideRight, detail_width));
  }
}

void HierarchyItemDelegate::paintHierarchyLines(QPainter *painter,
                                const QStyleOptionViewItem &option,
                                const QModelIndex &index, int depth) {
  if (depth <= 0 && !index.data(kHierarchyHasChildrenRole).toBool())
    return;
  // Leave five logical pixels of empty space around enable/disable toggles.
  constexpr int kToggleClearance = 5;
  painter->setPen(QPen(theme_color(QColor("#41443F")), 1));
  const QByteArray ancestors =
      index.data(kHierarchyAncestorLinesRole).toByteArray();
  const bool compact = index.data(kHierarchyCompactRole).toBool();
  const int branch_left = kHierarchyEnableLeft + (compact ? hierarchy_px(4) : 0);
  for (int level = 0; level + 1 < depth && level + 1 < ancestors.size();
       ++level) {
    if (ancestors[level + 1] == 0)
      continue;
    const int x = hierarchy_control_x(branch_left, level) + hierarchy_px(9);
    painter->drawLine(x, option.rect.top(), x, option.rect.bottom() + 1);
  }
  const bool action = index.data(Qt::UserRole + 1).toString() == QStringLiteral("particle-creation");
  if (depth > 0 && (!action || index.data(kHierarchyHasNextSiblingRole).toBool())) {
    const int parent_x =
        hierarchy_control_x(branch_left, depth - 1) + hierarchy_px(9);
    const bool object_row = index.data(kHierarchyStyledRole).toBool();
    int end_x = object_row
        ? hierarchy_control_x(kHierarchyEnableLeft, depth) - kToggleClearance
        : hierarchy_control_x(compact ? kHierarchyCompactNameLeft : kHierarchyNameLeft, depth) - hierarchy_px(34);
    // Expandable tag rows paint a disclosure chevron: stop before it.
    if (!object_row && !compact && index.data(kHierarchyHasChildrenRole).toBool())
      end_x = std::min(end_x, hierarchy_control_x(kHierarchyDisclosureLeft, depth) - kToggleClearance);
    painter->drawLine(parent_x, option.rect.top(), parent_x,
                      option.rect.center().y());
    if (index.data(kHierarchyHasNextSiblingRole).toBool())
      painter->drawLine(parent_x, option.rect.center().y(), parent_x,
                        option.rect.bottom() + 1);
    if (!action) {
      const int center_y = option.rect.center().y();
      // Material objects share the material-tag kind; only tag rows have a second segment.
      if (!compact && !object_row && hierarchy_tag_toggle(index)) {
        const int enable_x = hierarchy_control_x(kHierarchyEnableLeft, depth);
        painter->drawLine(parent_x, center_y, enable_x - kToggleClearance, center_y);
        painter->drawLine(enable_x + hierarchy_px(18) + kToggleClearance,
                          center_y, end_x, center_y);
      } else {
        painter->drawLine(parent_x, center_y, end_x, center_y);
      }
    }
  }
  if (index.data(kHierarchyHasChildrenRole).toBool() &&
      index.data(kHierarchyExpandedRole).toBool()) {
    const int x = hierarchy_control_x(branch_left, depth) + hierarchy_px(9);
    const bool artboard = index.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard");
    if (artboard)
      painter->drawLine(x, option.rect.center().y(),
          hierarchy_control_x(kHierarchyDisclosureLeft, depth) - hierarchy_px(4),
          option.rect.center().y());
    // Artboards and plain tag rows have no enable icon: join their branch directly.
    // Object rows and toggled tag rows start it below the enable icon's bottom edge.
    const bool enable_icon = (index.data(kHierarchyStyledRole).toBool() && !artboard) || hierarchy_tag_toggle(index);
    const int clearance = compact ? hierarchy_px(13) : enable_icon ? hierarchy_px(9) + kToggleClearance : 0;
    painter->drawLine(x, option.rect.center().y() + clearance, x,
                      option.rect.bottom() + 1);
  }
}

void annotate_hierarchy_rows(QTreeWidget &tree) {
  const auto visit = [&](auto &&self, QTreeWidgetItem *item, int depth,
                         const QByteArray &ancestor_lines,
                         bool has_next) -> void {
    item->setData(0, kHierarchyDepthRole, depth);
    item->setData(0, kHierarchyAncestorLinesRole, ancestor_lines);
    item->setData(0, kHierarchyHasNextSiblingRole, has_next);
    QList<QTreeWidgetItem*> visible;
    for (int i = 0; i < item->childCount(); ++i)
      if (!item->child(i)->isHidden()) visible.push_back(item->child(i));
    item->setData(0, kHierarchyHasChildrenRole, !visible.empty());
    item->setData(0, kHierarchyExpandedRole, item->isExpanded());
    QByteArray child_lines = ancestor_lines;
    child_lines.append(has_next ? '\1' : '\0');
    for (int index = 0; index < visible.size(); ++index)
      self(self, visible[index], depth + 1, child_lines, index + 1 < visible.size());
  };
  for (int index = 0; index < tree.topLevelItemCount(); ++index)
    visit(visit, tree.topLevelItem(index), 0, QByteArray{},
          index + 1 < tree.topLevelItemCount());
}

}  // namespace vecto::ui::windows
