#include "timeline_panel.hpp"

namespace vecto::ui::windows {

void TimelinePanel::queue_track_selection() {
  if (refreshing_) return;
  track_selection_pending_ = true;
  if (track_selection_mouse_down_ || track_selection_queued_) return;
  track_selection_queued_ = true;
  // Qt must finish updating its current index/range anchor before callbacks
  // can refresh the panel. A marquee is committed once, on release.
  QTimer::singleShot(0, this, [this] {
    track_selection_queued_ = false;
    if (!track_selection_mouse_down_ && track_selection_pending_) commit_track_selection();
  });
}

void TimelinePanel::commit_track_selection() {
  track_selection_pending_ = false;
  std::vector<core::Uuid> ids;
  std::vector<core::Uuid> owners;
  std::optional<core::Uuid> layer;
  std::vector<core::Uuid> layer_rows;
  std::optional<core::Uuid> primary_row;
  for (QTreeWidgetItemIterator it(tracks_, QTreeWidgetItemIterator::Selected); *it; ++it) {
    if (const auto selected = (*it)->data(0, kTimelineLayerRole).toString(); !selected.isEmpty()) {
      layer_rows.emplace_back(selected.toStdString());
      // The row clicked last is the primary: it becomes the key target and fills Attributes.
      if (*it == tracks_->currentItem() || !primary_row) primary_row = layer_rows.back();
    }
    // A track row under a layer also selects that layer as the key target.
    for (auto* parent = (*it)->parent(); parent && !layer; parent = parent->parent())
      if (const auto above = parent->data(0, kTimelineLayerRole).toString(); !above.isEmpty())
        layer = core::Uuid{above.toStdString()};
    const core::Uuid id{(*it)->data(0, Qt::UserRole).toString().toStdString()};
    if (editor_.session.document().find_container_animation_track(id)) ids.push_back(id);
    const core::Uuid owner{(*it)->data(0, Qt::UserRole+1).toString().toStdString()};
    if (editor_.session.document().contains_node(owner)) owners.push_back(owner);
  }
  if (primary_row) layer = primary_row;
  // Clicking a row chooses where keys go: a layer, or Base for anything outside one.
  command(editor_.timeline.set_record_layer(layer));
  // Layer rows show their settings in Attributes; the object selection stays as it was.
  if (!layer_rows.empty()) {
    (void)editor_.timeline.select_timeline_tracks({});
    std::erase(layer_rows, *layer);
    layer_rows.push_back(*layer);
    command(editor_.timeline.select_animation_layers(std::move(layer_rows)));
    return;
  }
  command(editor_.timeline.select_animation_layer({}));
  if (ids.empty() && !owners.empty()) {
    // Object-row clicks leave component inspection, even when that owner was
    // already selected. Retained tracks otherwise restore the old property row.
    (void)editor_.timeline.select_timeline_tracks({});
    command(editor_.session.set_selection(owners, owners.back(), false));
    return;
  }
  command(editor_.timeline.select_timeline_tracks(ids));
}

bool TimelinePanel::track_selection_event(QObject* watched, QEvent* event) {
  if (watched != tracks_ && watched != tracks_->viewport()) return false;
  if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace) {
      if (event->type() == QEvent::KeyPress) {
        commit_track_selection();
        if (const auto layers = editor_.timeline.selected_animation_layers(); !layers.empty())
          command(editor_.timeline.delete_animation_layer(layers));
        else command(editor_.timeline.delete_animation_tracks(editor_.timeline.timeline_selection().tracks));
      }
      event->accept();
      return true;
    }
  }
  if (watched == tracks_->viewport() &&
      (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease)) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton) {
      track_selection_mouse_down_ = event->type() == QEvent::MouseButtonPress;
      if (!track_selection_mouse_down_) queue_track_selection();
    }
  }
  return false;
}

void TimelinePanel::refresh_track_selection() {
  // A focus/inspector refresh may arrive between press and the queued release.
  // Native selection remains authoritative until that click is committed.
  if (track_selection_mouse_down_ || track_selection_pending_) return;
  const QSignalBlocker track_block(tracks_), key_block(keys_);
  const auto& selection = editor_.timeline.timeline_selection();
  for (QTreeWidgetItemIterator it(tracks_); *it; ++it) {
    const core::Uuid id{(*it)->data(0, Qt::UserRole).toString().toStdString()};
    const core::Uuid owner{(*it)->data(0, Qt::UserRole+1).toString().toStdString()};
    if (const auto layer = (*it)->data(0, kTimelineLayerRole).toString(); !layer.isEmpty()) {
      const auto layers = editor_.timeline.selected_animation_layers();
      (*it)->setSelected(std::ranges::find(layers, core::Uuid{layer.toStdString()}) != layers.end());
      continue;
    }
    (*it)->setSelected(!selection.layer && (std::ranges::find(selection.tracks, id) != selection.tracks.end() ||
        (selection.tracks.empty() && std::ranges::find(editor_.session.selection().ordered, owner) != editor_.session.selection().ordered.end())));
  }
  // Preserve the track tree's current index and native Shift-range anchor.
  // Only key-cell selection changes; no tree/table model reset is needed.
  if (dopeSheetActive()) {
    keys_->selectionModel()->clearSelection();
    for (const auto& ref : selection.keys) {
      const int row = keys_->trackRow(ref.track);
      const auto* track = editor_.session.document().find_container_animation_track(ref.track);
      if (row < 0 || !track) continue;
      const auto key = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
      if (key == track->keys.end()) continue;
      const auto column = static_cast<std::int64_t>(std::floor(key->frame)) - editor_.timeline.active_timeline().playback_start;
      if (column < 0 || column >= keys_->columnCount()) continue;
      keys_->selectKey(row, static_cast<int>(column));
    }
  }
  track_model_timeline_selection_ = selection;
  keys_->viewport()->update();
}

core::TimelineIntent TimelinePanel::dope_range_bounds() const {
  auto bounds = editor_.timeline.active_timeline();
  bounds.playback_end = bounds.playback_start + std::max(0, keys_->columnCount() - 1);
  return bounds;
}

core::TimelineIntent TimelinePanel::dope_visible_range() const {
  auto range = dope_range_bounds();
  const double cell = keys_->frameWidth();
  const int count = std::max(1, int(std::ceil(keys_->viewport()->width() / cell - 1e-9)));
  range.playback_start = std::min(range.playback_end,
      range.playback_start + int(std::floor(keys_->frameOffset() / cell + 1e-9)));
  range.playback_end = std::min(range.playback_end, range.playback_start + count - 1);
  return range;
}

void TimelinePanel::set_dope_visible_range(int start, int end) {
  const auto bounds = dope_range_bounds();
  start = std::clamp(start, bounds.playback_start, bounds.playback_end);
  end = std::clamp(end, start, bounds.playback_end);
  keys_->setVisibleFrames(start, end);
}

void TimelinePanel::setup_view_range(QWidget* parent, QVBoxLayout* layout) {
  view_range_ = new TimelinePowerSlider(editor_, {}, TimelinePowerSlider::ViewRange{
      [this] { return dope_range_bounds(); }, [this] { return dope_visible_range(); },
      [this](int start, int end) { set_dope_visible_range(start, end); }}, parent);
  layout->addWidget(view_range_);
  keys_->viewChanged = [this] { view_range_->refresh(); position_playhead(); };
}

void TimelinePanel::setup_visibility_filters(QWidget* parent, QVBoxLayout* layout) {
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0); row->setSpacing(4);
  filter_ = new QComboBox(parent);
  filter_->setObjectName(QStringLiteral("timelineFilter"));
  filter_->setAccessibleName(QStringLiteral("Timeline scope"));
  filter_->setToolTip(QStringLiteral("Show selected objects or the whole document"));
  filter_->addItems({QStringLiteral("Selection"), QStringLiteral("Document")});
  content_filter_ = new QComboBox(parent);
  content_filter_->setObjectName(QStringLiteral("timelineContentFilter"));
  content_filter_->setAccessibleName(QStringLiteral("Timeline object filter"));
  content_filter_->setToolTip(QStringLiteral("Show all objects or animated objects only"));
  content_filter_->addItems({QStringLiteral("All Objects"), QStringLiteral("Animated Only")});
  row->addWidget(filter_, 1); row->addWidget(content_filter_, 1); layout->addLayout(row);
  connect(filter_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (!refreshing_) command(editor_.timeline.set_timeline_filter(
        index == 0 ? core::TimelineFilter::selection : core::TimelineFilter::document));
  });
  connect(content_filter_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_) return;
    animated_only_ = index == 1; track_model_valid_ = false; refresh();
  });
}

void TimelinePanel::setup_visibility_ui(QWidget* dope) {
  drawing_views_ = new DopeSheetPresentation(editor_, *drawing_lane_, *tracks_, [this] {
    cancel_key_drag(); keys_->cancelRangeDrag(); track_model_valid_ = false; rebuild_tracks();
  });
  auto* row = new QHBoxLayout(dope);
  row->setContentsMargins(0, 0, 0, 0); row->setSpacing(4);
  auto* rail = new QWidget(dope);
  rail->setObjectName(QStringLiteral("timelineDopeSheetToolRail"));
  rail->setFixedWidth(34);
  auto* tools = new QVBoxLayout(rail);
  tools->setContentsMargins(0, 0, 0, 0); tools->setSpacing(3);
  auto* link = icon_button(u"timeline-link", QStringLiteral("Link"), rail);
  link->setObjectName("timelineLinkTool"); link->setCheckable(true);
  link->setToolTip("Link: moving or resizing a visibility strip also retimes its object's keys within that strip.");
  tools->addWidget(link, 0, Qt::AlignLeft);
  auto* divider = new QFrame(rail); divider->setFrameShape(QFrame::HLine);
  divider->setObjectName("timelineToolDivider"); tools->addWidget(divider);
  select_tool_ = icon_button(u"timeline-marquee", QStringLiteral("Select Marquee"), rail);
  select_tool_->setObjectName("timelineSelectMarqueeTool"); select_tool_->setCheckable(true);
  select_tool_->setChecked(true);
  select_tool_->setToolTip("Select Marquee: drag anywhere in empty space to select keys. Shift adds, Ctrl toggles. Drag selected keys to move; Alt-drag duplicates. Ctrl-click an empty track cell to add a key.");
  scale_tool_ = icon_button(u"timeline-scale", QStringLiteral("Scale"), rail);
  scale_tool_->setObjectName("timelineScaleTool"); scale_tool_->setCheckable(true);
  scale_tool_->setToolTip("Scale selected keys, tracks, or object strips. Drag the four corners to shape timing; drag the top/bottom midpoint to stagger objects, sharing each object's delay across its selected keys and property channels. L/C/R in the vertical middle retain left/center/right scaling. Link includes keys when editing object strips. Right-click returns to Select Marquee.");
  cut_tool_ = icon_button(u"scissors", QStringLiteral("Visibility Range Tool"), rail);
  cut_tool_->setObjectName("timelineVisibilityRangeTool"); cut_tool_->setCheckable(true);
  cut_tool_->setToolTip("Visibility Range Tool: click a strip to switch On/Inherit across its visible regions. Drag to hide a range or show a gap. Alt reverses the drag operation. Escape cancels.");
  for (auto* tool : {select_tool_, scale_tool_, cut_tool_}) {
    tools->addWidget(tool, 0, Qt::AlignLeft);
  }
  tools->addStretch();
  auto* view = new QVBoxLayout;
  view->setContentsMargins(0, 0, 0, 0); view->setSpacing(0);
  view->addWidget(keys_, 1);
  tween_footer_ = new QWidget(dope);
  auto* footer = new QHBoxLayout(tween_footer_); footer->setContentsMargins(0, 0, 0, 0);
  view->addWidget(tween_footer_);
  setup_view_range(dope, view);
  row->addWidget(rail); row->addLayout(view, 1);
  connect(link, &QPushButton::toggled, this, [this](bool enabled) {
    keys_->cancelRangeDrag(); keys_->setLinkKeys(enabled);
  });
  connect(select_tool_, &QPushButton::clicked, this, [this] { set_dope_tool(0); });
  connect(scale_tool_, &QPushButton::clicked, this, [this](bool enabled) { set_dope_tool(enabled ? 1 : 0); });
  connect(cut_tool_, &QPushButton::clicked, this, [this](bool enabled) { set_dope_tool(enabled ? 2 : 0); });
  tracks_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  tracks_->setUniformRowHeights(true);
  tracks_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  tracks_->header()->setStretchLastSection(false);
  tracks_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  keys_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  const int header_height = std::max(42,keys_->horizontalHeader()->sizeHint().height());
  tracks_->header()->setFixedHeight(header_height); keys_->horizontalHeader()->setFixedHeight(header_height);
  // Filters occupy space below the tree only. Keep a shared pixel scroll range
  // so the full-height key area still aligns with the shorter tree at the end.
  const auto sync_scroll_range = [this] {
    keys_->verticalScrollBar()->setRange(tracks_->verticalScrollBar()->minimum(),
                                        tracks_->verticalScrollBar()->maximum());
  };
  connect(tracks_->verticalScrollBar(), &QScrollBar::rangeChanged, this, sync_scroll_range);
  connect(keys_->verticalScrollBar(), &QScrollBar::rangeChanged, this, sync_scroll_range);
  connect(tracks_->verticalScrollBar(), &QScrollBar::valueChanged, keys_->verticalScrollBar(), &QScrollBar::setValue);
  connect(keys_->verticalScrollBar(), &QScrollBar::valueChanged, tracks_->verticalScrollBar(), &QScrollBar::setValue);
  connect(tracks_, &QTreeWidget::itemCollapsed, this, [this] { sync_visibility_rows(); });
  connect(tracks_, &QTreeWidget::itemExpanded, this, [this] { sync_visibility_rows(); });
}

void TimelinePanel::set_dope_tool(int tool) {
  cancel_key_drag(); keys_->cancelRangeDrag();
  // Commands use clicked; toggled must reach the shared icon-state binding.
  select_tool_->setChecked(tool == 0); scale_tool_->setChecked(tool == 1); cut_tool_->setChecked(tool == 2);
  keys_->setRangeTool(tool == 2); keys_->setScaleTool(tool == 1);
  keys_->viewport()->unsetCursor(); mode_->setCurrentIndex(0);
}

void TimelinePanel::sync_visibility_rows() {
  if (!dopeSheetActive()) return;
  for (QTreeWidgetItemIterator it(tracks_); *it; ++it) {
    const int row = (*it)->data(0, Qt::UserRole+2).toInt();
    bool hidden = false;
    for (auto* parent = (*it)->parent(); parent; parent = parent->parent()) hidden |= !parent->isExpanded();
    keys_->setRowHidden(row, hidden);
  }
}

}  // namespace vecto::ui::windows
