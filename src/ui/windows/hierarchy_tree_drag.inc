  QPixmap compactDragPixmap(const QModelIndexList& items) const {
    const int shown = std::min(3, static_cast<int>(items.size()));
    const int padding = hierarchy_px(8);
    const int thumbnail_size = hierarchy_px(26);
    const int name_left = padding + thumbnail_size + hierarchy_px(6);
    const bool has_more = items.size() > shown;
    QFont name_font = font();
    name_font.setPixelSize(hierarchy_px(13));
    const auto label = [](const QModelIndex& row) {
      const auto name = row.data(kHierarchyNameRole).toString();
      return name.isEmpty() ? row.data(Qt::DisplayRole).toString() : name;
    };
    int name_width = 0;
    for (int i = 0; i < shown; ++i) {
      QFont row_font = name_font;
      if (items[i].data(kHierarchyDepthRole).toInt() == 0)
        row_font.setWeight(QFont::DemiBold);
      name_width = std::max(name_width, QFontMetrics(row_font).horizontalAdvance(label(items[i])));
    }
    const QString more = QStringLiteral("+%1 more").arg(items.size() - shown);
    if (has_more) name_width = std::max(name_width, QFontMetrics(name_font).horizontalAdvance(more));
    name_width = std::clamp(name_width, hierarchy_px(40), hierarchy_px(280));
    const QSize size(name_left + name_width + padding,
                     (shown + (has_more ? 1 : 0)) * kHierarchyRowHeight);
    const qreal dpr = viewport()->devicePixelRatioF();
    QPixmap pixmap(QSize(qCeil(size.width() * dpr), qCeil(size.height() * dpr)));
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#5A4934"), 1));
    painter.setBrush(QColor("#272825"));
    const qreal radius = ui_corner_radius(hierarchy_px(6), this);
    painter.drawRoundedRect(QRect(QPoint{}, size).adjusted(1, 1, -1, -1), radius, radius);
    for (int i = 0; i < shown; ++i) {
      const auto& item = items[i];
      const int depth = item.data(kHierarchyDepthRole).toInt();
      const int top = i * kHierarchyRowHeight;
      QStyleOptionViewItem option;
      initViewItemOption(&option);
      option.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver | QStyle::State_HasFocus);
      option.rect = QRect(0, 0, viewport()->width(), kHierarchyRowHeight);
      const QRect source_thumbnail = hierarchy_swatch_rect(option.rect, depth);
      const QRect thumbnail(padding, top + source_thumbnail.top(), thumbnail_size, thumbnail_size);
      // Reuse the live row's thumbnail painter, excluding controls, branches and badges.
      painter.save();
      painter.setClipRect(thumbnail.adjusted(-1, -1, 1, 1));
      painter.translate(padding - source_thumbnail.left(), top);
      itemDelegate()->paint(&painter, option, item);
      painter.restore();
      QFont row_font = name_font;
      if (depth == 0) row_font.setWeight(QFont::DemiBold);
      painter.setFont(row_font);
      painter.setPen(QColor("#F0E7DD"));
      painter.drawText(QRect(name_left, top, name_width, kHierarchyRowHeight),
          Qt::AlignVCenter | Qt::AlignLeft,
          painter.fontMetrics().elidedText(label(item), Qt::ElideRight, name_width));
    }
    if (has_more) {
      painter.setFont(name_font);
      painter.setPen(QColor("#858984"));
      painter.drawText(QRect(padding, shown * kHierarchyRowHeight, size.width() - 2 * padding,
                            kHierarchyRowHeight), Qt::AlignCenter, more);
    }
    return pixmap;
  }

  void executeCompactDrag(const QModelIndexList& items, Qt::DropActions supported) {
    if (items.isEmpty()) return;
    auto* mime = model()->mimeData(items);
    if (!mime) return;
    // Paint the preview before the source rows are muted.
    const QPixmap preview = compactDragPixmap(items);
    QList<QPersistentModelIndex> sources;
    for (const auto& item : items) {
      sources.push_back(item);
      model()->setData(item, true, kHierarchyDragSourceRole);
    }
    viewport()->update();
    QDrag drag(this);
    drag.setMimeData(mime);
    drag.setPixmap(preview);
    drag.setHotSpot(QPoint(hierarchy_px(8), kHierarchyRowHeight / 2));
    // The Editor's drop commands own moves; Qt must not delete source model rows.
    drag.exec(supported | Qt::CopyAction, defaultDropAction());
    for (const auto& index : sources)
      if (index.isValid()) model()->setData(index, QVariant{}, kHierarchyDragSourceRole);
    viewport()->update();
  }
