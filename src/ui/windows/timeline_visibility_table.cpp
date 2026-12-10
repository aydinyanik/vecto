#include "timeline_visibility_table.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "timeline_drawing_lane.hpp"
#include "../system_cursor.hpp"

#include <algorithm>

namespace vecto::ui::windows {

TimelineVisibilityTable::TimelineVisibilityTable(core::EditorServices& editor, std::function<void(const core::ActionResult&)> command,
                        QWidget* parent)
  : QTableView(parent), editor_(editor), command_(std::move(command)), key_model_(new TimelineKeyModel(this)),
      pointer_(this, [this](QPointF point) { apply_drag(point); }) {
  setModel(key_model_);
  setHorizontalHeader(new TimelineFrameHeader(editor_, this));
  setShowGrid(false);
  setItemDelegate(new QStyledItemDelegate(this));
  connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this](int offset) {
    sync_frame_geometry(frameWidth(), offset);
  });
}

void TimelineVisibilityTable::setRows(std::vector<TimelineObjectRow> rows) {
  rows_ = std::move(rows);
  refreshObjectColors(); visuals_.clear(); viewport()->update();
}

void TimelineVisibilityTable::refreshObjectColors() {
  // Settings are label metadata, read on model/color edits, never in paint.
  for (auto& row : rows_) row.color = timeline_object_color(row.owner);
  viewport()->update();
}

const std::vector<TimelineObjectRow>& TimelineVisibilityTable::rows() const { return rows_; }

TimelineKeyModel& TimelineVisibilityTable::keyModel() const { return *key_model_; }

const TimelineKeyCell* TimelineVisibilityTable::keyCell(int row, int column) const { return key_model_->cell(row, column); }

QModelIndex TimelineVisibilityTable::keyIndex(int row, int column) const {
  return keyCell(row, column) ? key_model_->index(row, column) : QModelIndex{};
}

QModelIndex TimelineVisibilityTable::keyAt(const QPoint& point) const {
  const auto index = indexAt(point);
  return index.isValid() ? keyIndex(index.row(), index.column()) : QModelIndex{};
}

QModelIndexList TimelineVisibilityTable::selectedKeys() const {
  QModelIndexList keys;
  for (const auto& index : selectionModel()->selectedIndexes())
    if (keyCell(index.row(), index.column())) keys.push_back(index);
  return keys;
}

void TimelineVisibilityTable::selectKey(int row, int column, bool selected) {
  if (const auto index = keyIndex(row, column); index.isValid())
    selectionModel()->select(index, selected ? QItemSelectionModel::Select : QItemSelectionModel::Deselect);
}

int TimelineVisibilityTable::rowCount() const { return key_model_->rowCount(); }

int TimelineVisibilityTable::columnCount() const { return key_model_->columnCount(); }

int TimelineVisibilityTable::trackRow(const core::Uuid& track) const {
  for (std::size_t i = 0; i < rows_.size(); ++i) if (rows_[i].track == track) return static_cast<int>(i);
  return -1;
}

void TimelineVisibilityTable::setRangeTool(bool active) { range_tool_ = active; viewport()->update(); }

bool TimelineVisibilityTable::rangeTool() const { return range_tool_; }

bool TimelineVisibilityTable::rangeDragging() const { return gesture_.has_value(); }

void TimelineVisibilityTable::setLinkKeys(bool enabled) { link_keys_ = enabled; }

bool TimelineVisibilityTable::linkKeys() const { return link_keys_; }

double TimelineVisibilityTable::frameWidth() const { return frame_header()->frameWidth(); }

double TimelineVisibilityTable::frameOffset() const { return frame_header()->frameOffset(); }

double TimelineVisibilityTable::frameAt(double x) const { return frame_header()->frameAt(x); }

double TimelineVisibilityTable::frameX(double frame) const { return frame_header()->frameX(frame); }

void TimelineVisibilityTable::setFrameWidth(double width) {
  const double minimum = double(std::max(1, viewport()->width())) / std::max(1, columnCount());
  width = std::clamp(width, minimum, double(std::max(1, viewport()->width())));
  sync_frame_geometry(width, frameOffset() / frameWidth() * width);
}

void TimelineVisibilityTable::setVisibleFrames(int start, int end) {
  const double width = double(std::max(1, viewport()->width())) / (double(end) - start + 1);
  sync_frame_geometry(width, (double(start) - editor_.timeline.active_timeline().playback_start) * width);
}

int TimelineVisibilityTable::columnAt(int x) const {
  const int column = int(std::floor((x + frameOffset()) / frameWidth()));
  return column >= 0 && column < columnCount() ? column : -1;
}

QModelIndex TimelineVisibilityTable::indexAt(const QPoint& point) const {
  const int row = rowAt(point.y());
  if (row < 0) return {};
  int column = columnAt(point.x());
  // Fractional key times can put markers outside their integer storage cells.
  // Hit the painted position so tooltips and selection follow the exact time.
  if (std::abs(point.y() - rowViewportPosition(row) - rowHeight(row) / 2.0) <= 8) {
    double distance = 8;
    const int start = editor_.timeline.active_timeline().playback_start;
    const int first = std::max(0, int(std::floor(frameAt(point.x() - 8))) - start);
    const int last = std::min(columnCount()-1, int(std::floor(frameAt(point.x() + 8))) - start);
    for (int candidate = first; candidate <= last; ++candidate) {
      const auto* key = keyCell(row, candidate);
      if (!key) continue;
      const double delta = std::abs(frameX(key->frame) - point.x());
      if (delta < distance) { distance = delta; column = candidate; }
    }
  }
  return column < 0 ? QModelIndex{} : model()->index(row, column);
}

QRect TimelineVisibilityTable::visualRect(const QModelIndex& index) const {
  if (!index.isValid() || isRowHidden(index.row())) return {};
  return QRectF(index.column() * frameWidth() - frameOffset(), rowViewportPosition(index.row()),
      frameWidth(), rowHeight(index.row())).toAlignedRect();
}

void TimelineVisibilityTable::scrollTo(const QModelIndex& index, ScrollHint hint) {
  double offset = frameOffset();
  {
    const QSignalBlocker block(horizontalScrollBar());
    QTableView::scrollTo(index, hint);
  }
  if (index.isValid()) {
    const double left = index.column() * frameWidth(), right = left + frameWidth();
    if (hint == PositionAtCenter) offset = (left + right - viewport()->width()) / 2;
    else if (left < offset) offset = left;
    else if (right > offset + viewport()->width()) offset = right - viewport()->width();
  }
  sync_frame_geometry(frameWidth(), offset);
}

void TimelineVisibilityTable::cancelRangeDrag() {
  if (!gesture_) return;
  pointer_.discard(); const bool active = gesture_->started;
  const auto anchor = gesture_->frame;
  gesture_.reset(); viewport()->releaseMouse();
  if (active) command_(editor_.session.cancel_transaction());
  // A cancelled move should continue inspecting the original region.
  if (!editor_.session.selection().ordered.empty())
    command_(editor_.timeline.select_visibility_region(editor_.session.selection().ordered.front(), anchor));
  viewport()->update();
}

void TimelineVisibilityTable::updateGeometries() {
  const QSignalBlocker block(horizontalScrollBar());
  QTableView::updateGeometries();
  if (dynamic_cast<TimelineFrameHeader*>(horizontalHeader()))
    sync_frame_geometry(frameWidth(), frameOffset());
}

void TimelineVisibilityTable::paintEvent(QPaintEvent*) {
  if (drawing_lane_) drawing_lane_->prune_waveforms();
  QPainter painter(viewport());
  painter.fillRect(viewport()->rect(), palette().base());
  const auto revision = editor_.session.document().mutation_revision();
  const int width = viewport()->width();
  const double scroll = frameOffset(), cell = frameWidth();
  const double step = frame_header()->labelStep();
  const auto& timeline = editor_.timeline.active_timeline();
  const double first_frame = std::max(double(timeline.playback_start), std::ceil(frameAt(0) / step) * step);
  const double last_frame = std::min(double(timeline.playback_end), frameAt(width));
  painter.setPen(QColor("#34373c"));
  for (double frame = first_frame; frame <= last_frame; frame += step) {
    const double x = frameX(frame);
    painter.drawLine(QPointF(x, 0), QPointF(x, viewport()->height()));
  }
  if (revision != cache_revision_ || scroll != cache_scroll_ || width != cache_width_ || cell != cache_cell_) {
    visuals_.clear(); cache_revision_ = revision; cache_scroll_ = scroll; cache_width_ = width; cache_cell_ = cell;
  }
  const int first = std::max(0, rowAt(0));
  const auto selected = selectedKeys();
  for (int row = first; row < static_cast<int>(rows_.size()); ++row) {
    if (isRowHidden(row)) continue;
    const int top = rowViewportPosition(row), height = rowHeight(row);
    if (top > viewport()->height()) break;
    const auto& data = rows_[static_cast<std::size_t>(row)];
    if (data.track) for (const auto& key : selected)
      if (key.row() == row) painter.fillRect(visualRect(key), palette().highlight());
    if (editor_.session.document().visibility_of(data.owner)) paint_bands(painter, row, data, top, height);
    painter.setPen(QColor("#333333"));
    painter.drawLine(0, top + height - 1, width, top + height - 1);
    if (data.track) paint_keys(painter, row);
  }
  if (gesture_ && gesture_->cut && gesture_->started) {
    const double a = frameX(gesture_->frame), b = frameX(gesture_->last_frame);
    painter.fillRect(QRectF(std::min(a,b), 0, std::abs(b-a), viewport()->height()),
        gesture_->value == core::Visibility::off ? QColor(190,90,80,35) : QColor(110,165,120,35));
  }
  paint_key_overlays(painter);
}

TimelineFrameHeader* TimelineVisibilityTable::frame_header() const {
  return static_cast<TimelineFrameHeader*>(horizontalHeader());
}

void TimelineVisibilityTable::sync_frame_geometry(double width, double offset) {
  const double maximum = std::max(0.0, columnCount() * width - viewport()->width());
  offset = std::clamp(offset, 0.0, maximum);
  frame_header()->setFrameGeometry(width, offset);
  {
    const QSignalBlocker block(horizontalScrollBar());
    horizontalScrollBar()->setRange(0, int(std::ceil(maximum)));
    horizontalScrollBar()->setPageStep(viewport()->width());
    horizontalScrollBar()->setValue(int(std::round(offset)));
  }
  viewport()->update();
  if (viewChanged) viewChanged();
}

auto TimelineVisibilityTable::visual(const core::Uuid& owner) -> Visual& {
  const auto found = visuals_.find(owner.text());
  if (found != visuals_.end()) return found->second;
  const auto& document = editor_.session.document();
  Visual result;
  result.editable = core::visibility_regions_editable(document, owner);
  const auto* local = document.find_container_animation_track(owner, core::kNodeVisibility);
  const auto base = *document.visibility_of(owner);
  const int width = viewport()->width();
  const bool repeated = local && local->enabled &&
      (local->settings.before != core::AnimationExtrapolation::hold ||
       local->settings.after != core::AnimationExtrapolation::hold);
  const auto append_mode = [&](double x, core::Visibility mode) {
    const bool inherit = mode == core::Visibility::inherit;
    if (result.modes.empty()) result.modes.push_back({-16, width+16.0, inherit});
    else if (result.modes.back().inherit != inherit) {
      result.modes.back().right = x;
      result.modes.push_back({x, width+16.0, inherit});
    }
  };
  if (!repeated) {
    result.bands = core::visibility_regions(document, owner);
    append_mode(-16, core::visibility_at(document, owner, frameAt(-16)));
    if (local && local->enabled) for (const auto& key : local->keys) {
      const double x = frameX(key.frame);
      if (x <= -16) continue;
      if (x >= width+16) break;
      append_mode(x, static_cast<core::Visibility>(std::get<std::int64_t>(key.value)));
    }
  }
  // Cache viewport-resolution masks; playback repaint does no document sampling.
  // Parent masking is separate so editing a child's local strip never edits a parent.
  std::vector<std::pair<core::Visibility,const core::AnimationTrack*>> parents;
  const auto add = [&](const core::Uuid& id) {
    parents.emplace_back(document.visibility_of(id).value_or(core::Visibility::inherit),
        document.find_container_animation_track(id, core::kNodeVisibility));
  };
  const auto* board = document.owning_artboard(owner);
  if (board && board->id != owner)
    parents.emplace_back(board->visibility, document.find_container_animation_track(board->id, core::kNodeVisibility));
  for (auto parent = document.parent_of(owner); parent; parent = document.parent_of(*parent))
    if (!board || *parent != board->id) add(*parent);
  const auto sampled = [](auto base, const auto* track, double frame) {
    if (track) if (const auto value = core::sample_track(*track, frame))
      return static_cast<core::Visibility>(std::get<std::int64_t>(*value));
    return base;
  };
  bool inherited = false, visible = false;
  double mask_start = 0;
  for (int x = 0; x <= width; ++x) {
    const double frame = frameAt(x);
    const bool hidden = x < width && std::ranges::any_of(parents, [&](const auto& parent) {
      return sampled(parent.first, parent.second, frame) == core::Visibility::off;
    });
    if (hidden != inherited) {
      if (hidden) mask_start = x;
      else result.inherited.emplace_back(mask_start, x);
      inherited = hidden;
    }
    if (repeated) {
      const auto mode = sampled(base, local, frame);
      append_mode(x, mode);
      const bool next = mode != core::Visibility::off;
      if (x == 0) result.bands.push_back({{}, {}, next});
      else if (next != visible) { result.bands.back().end = frame; result.bands.push_back({frame, {}, next}); }
      visible = next;
    }
  }
  return visuals_.emplace(owner.text(), std::move(result)).first->second;
}

void TimelineVisibilityTable::paint_bands(QPainter& painter, int row, const TimelineObjectRow& data, int top, int height) {
  if (drawing_lane_ && drawing_lane_->view() != 0) {
    drawing_lane_->paint(painter, data.owner, QRectF(0, top, viewport()->width(), height)); return;
  }
  const auto color = data.color;
  const auto& view = visual(data.owner);
  const bool selected = std::ranges::find(editor_.session.selection().ordered, data.owner) != editor_.session.selection().ordered.end();
  painter.fillRect(QRect(0, top, viewport()->width(), height), QColor(0,0,0,28));
  // Drawing Layer rows keep the visibility strip slim, below their cel bars.
  const bool lane = !data.track && drawing_lane_ && drawing_lane_->row_height(data.owner) > 0;
  const double strip_height = lane ? 8 : 16, strip_top = lane ? top + height - 10 : top + (height - 16) / 2.0;
  for (const auto& band : view.bands) {
    if (!band.visible) continue;
    const double a = band.start ? frameX(*band.start) : -16;
    const double b = band.end ? frameX(*band.end) : viewport()->width()+16;
    if (b < 0 || a > viewport()->width()) continue;
    const double left = std::max(-16.0, a), right = std::min(viewport()->width()+16.0, b);
    if (data.track) {
      auto fill = color; fill.setAlpha(27);
      painter.fillRect(QRectF(left, top, right-left, height-1), fill);
    } else {
      const bool current = selected && (!band.start || editor_.timeline.visibility_region_frame() >= *band.start) &&
          (!band.end || editor_.timeline.visibility_region_frame() < *band.end);
      auto fill = color; fill.setAlpha(view.editable ? 135 : 65);
      const int active = row == hover_row_ && hover_frame_ >= band.start.value_or(-1e9) &&
          hover_frame_ <= band.end.value_or(1e9) ? hover_part_ : 2;
      for (auto span = std::ranges::upper_bound(view.modes, left, {}, &ModeSpan::right);
           span != view.modes.end() && span->left < right; ++span) {
        const auto& mode = *span;
        painter.save();
        painter.setClipRect(QRectF(mode.left, top, mode.right-mode.left, height), Qt::IntersectClip);
        paint_timeline_range(painter, QRectF(left, strip_top, right-left, strip_height),
            view.editable && band.start && a >= 0, view.editable && band.end && b <= viewport()->width(), active,
            {fill, current ? color.lighter(155) : color.darker(125), color, color.lighter(165)},
            mode.inherit ? Qt::DashLine : Qt::SolidLine);
        painter.restore();
      }
    }
  }
  painter.save(); painter.setClipRect(QRect(0,top,viewport()->width(),height));
  for (const auto& mask : view.inherited) {
    const QRectF rect(mask.first, top, mask.second-mask.first, height-1);
    painter.fillRect(rect, QColor(0,0,0,65));
    painter.fillRect(rect, QBrush(QColor(190,190,190,30), Qt::BDiagPattern));
  }
  painter.restore();
  if (!data.track && drawing_lane_) drawing_lane_->paint(painter, data.owner, QRectF(0, top, viewport()->width(), height));
}

void TimelineVisibilityTable::paint_keys(QPainter& painter, int row) {
  const int start = editor_.timeline.active_timeline().playback_start;
  const int first = std::max(0, int(std::floor(frameAt(-8))) - start);
  const int last = std::min(columnCount()-1, int(std::floor(frameAt(viewport()->width()+8))) - start);
  const auto& cells = key_model_->cells(row);
  const QColor color = key_model_->color(row);
  for (auto key = std::ranges::lower_bound(cells, first, {}, &TimelineKeyCell::column);
       key != cells.end() && key->column <= last; ++key) {
    const auto index = key_model_->index(row, key->column);
    const QRect rect = visualRect(index);
    paint_keyframe_marker(painter, QPointF(frameX(key->frame), rowViewportPosition(row) + rowHeight(row) / 2.0),
        key->marker, color, selectionModel()->isSelected(index));
    const auto count = key->keys.size();
    if (count > 1) {
      painter.save(); auto font = painter.font(); font.setPointSizeF(7); painter.setFont(font);
      painter.setPen(QColor("#dddddd"));
      painter.drawText(rect.adjusted(0,0,-1,0), Qt::AlignTop|Qt::AlignRight,
          count > 9 ? QStringLiteral("9+") : QString::number(count)); painter.restore();
    }
  }
}

auto TimelineVisibilityTable::selectedScaleRows() const -> std::optional<ScaleSelection> {
  ScaleSelection selection;
  const double frame = editor_.timeline.visibility_region_frame();
  const auto& selected = editor_.timeline.timeline_selection();
  for (int row = 0; row < int(rows_.size()); ++row) {
    if (isRowHidden(row)) continue;
    const auto& item = rows_[row];
    ScaleRow target;
    if (item.track) {
      const auto* track = editor_.session.document().find_container_animation_track(*item.track);
      if (!track) continue;
      const bool whole_track = selected.keys.empty() &&
          std::ranges::find(selected.tracks, track->id) != selected.tracks.end();
      for (const auto& key : track->keys) {
        const core::TrackKeyRef ref{track->id, key.id};
        if (!whole_track && std::ranges::find(selected.keys, ref) == selected.keys.end()) continue;
        if (target.keys.empty()) target.first = target.last = key.frame;
        else { target.first = std::min(target.first, key.frame); target.last = std::max(target.last, key.frame); }
        target.keys.push_back(ref);
      }
      if (target.keys.empty()) continue;
    } else {
      if (!selected.keys.empty() || !selected.tracks.empty() ||
          std::ranges::find(editor_.session.selection().ordered, item.owner) == editor_.session.selection().ordered.end()) continue;
      auto region = core::visibility_region_at(editor_.session.document(), item.owner, frame);
      if (!region.visible) {
        double nearest = std::numeric_limits<double>::max();
        for (const auto& candidate : core::visibility_regions(editor_.session.document(), item.owner)) {
          if (!candidate.visible || !candidate.start || !candidate.end) continue;
          const double distance = std::abs(frame - std::clamp(frame, *candidate.start, *candidate.end));
          if (distance < nearest) { nearest = distance; region = candidate; }
        }
      }
      if (!region.visible || !region.start || !region.end) continue;
      target.owner = item.owner; target.first = *region.start; target.last = *region.end;
      target.visibility_frame = (target.first + target.last) * .5;
    }
    const int top = rowViewportPosition(row), bottom = top + rowHeight(row);
    if (selection.rows.empty()) selection.bounds = {target.first, target.last, top, bottom};
    else {
      selection.bounds.first = std::min(selection.bounds.first, target.first);
      selection.bounds.last = std::max(selection.bounds.last, target.last);
      selection.bounds.top = std::min(selection.bounds.top, top);
      selection.bounds.bottom = std::max(selection.bounds.bottom, bottom);
    }
    const auto object = std::ranges::find(selection.objects, item.owner);
    target.object_index = std::size_t(object - selection.objects.begin());
    if (object == selection.objects.end()) selection.objects.push_back(item.owner);
    selection.rows.push_back(std::move(target));
  }
  return selection.rows.empty() ? std::nullopt : std::optional{std::move(selection)};
}

auto TimelineVisibilityTable::selectedKeyBounds() const -> std::optional<KeyBounds> {
  const auto selection = selectedScaleRows();
  return selection ? std::optional{selection->bounds} : std::nullopt;
}

void TimelineVisibilityTable::setScalePreview(std::optional<KeyBounds> bounds, std::array<double, 4> offsets) {
  scale_preview_bounds_ = bounds; scale_preview_offsets_ = offsets; viewport()->update();
}

QPointF TimelineVisibilityTable::envelopeHandlePoint(const KeyBounds& bounds, int handle, std::array<double, 4> offsets) const {
  const double left = handle == 2 || handle == 3 || handle == 5 ? offsets[2] : offsets[0];
  const double right = handle == 2 || handle == 3 || handle == 5 ? offsets[3] : offsets[1];
  const double frame = handle >= 4 ? (bounds.first + left + bounds.last + right) * .5
      : handle % 2 ? bounds.last + right : bounds.first + left;
  const int y = handle == 2 || handle == 3 || handle == 5 ? bounds.bottom : bounds.top;
  return {frameX(frame), double(std::clamp(y, 7, std::max(7, viewport()->height() - 7)))};
}

int TimelineVisibilityTable::envelopeHandleAt(QPointF point) const {
  const auto bounds = selectedKeyBounds();
  if (!scale_tool_ || !bounds) return -1;
  for (int i = bounds->first == bounds->last ? 4 : 0; i < 6; ++i)
    if ((envelopeHandlePoint(*bounds, i) - point).manhattanLength() <= 10) return i;
  return -1;
}

void TimelineVisibilityTable::setMarquee(std::optional<QRectF> rect) { marquee_ = rect; viewport()->update(); }

void TimelineVisibilityTable::setScaleTool(bool enabled) { scale_tool_ = enabled; updateScaleHover({}); viewport()->update(); }

bool TimelineVisibilityTable::scaleTool() const { return scale_tool_; }

int TimelineVisibilityTable::scaleAnchor() const { return scale_anchor_; }

void TimelineVisibilityTable::setScaleAnchor(int anchor) { scale_anchor_ = anchor; viewport()->update(); }

QPointF TimelineVisibilityTable::scaleAnchorPoint(const KeyBounds& bounds, int anchor) const {
  return {frameX(std::lerp(bounds.first, bounds.last, anchor * .5)),
      std::clamp((bounds.top + bounds.bottom) * .5, 12., double(std::max(12, viewport()->height() - 12)))};
}

int TimelineVisibilityTable::scaleAnchorAt(QPointF point) const {
  const auto bounds = selectedKeyBounds();
  if (!scale_tool_ || !bounds || bounds->first == bounds->last) return -1;
  for (int i = 0; i < 3; ++i)
    if ((scaleAnchorPoint(*bounds, i) - point).manhattanLength() <= 9) return i;
  return -1;
}

bool TimelineVisibilityTable::updateScaleHover(std::optional<QPointF> point) {
  const int anchor = scale_tool_ && point ? scaleAnchorAt(*point) : -1;
  const bool handle = anchor >= 0 || (scale_tool_ && point && envelopeHandleAt(*point) >= 0);
  if (handle) viewport()->setCursor(system_cursor(Qt::SizeHorCursor));
  else if (viewport()->cursor() == system_cursor(Qt::SizeHorCursor)) viewport()->unsetCursor();
  if (scale_hover_anchor_ != anchor) {
    scale_hover_anchor_ = anchor; viewport()->update();
  }
  return handle;
}

void TimelineVisibilityTable::paint_key_overlays(QPainter& painter) {
  if (scale_tool_) if (const auto bounds = scale_preview_bounds_ ? scale_preview_bounds_ : selectedKeyBounds()) {
    painter.save();
    const QColor accent("#e2b46f");
    painter.setPen(QPen(accent, 1, Qt::DashLine));
    const auto offsets = scale_preview_bounds_ ? scale_preview_offsets_ : std::array<double, 4>{};
    auto anchor_bounds = *bounds;
    anchor_bounds.first += (offsets[0] + offsets[2]) * .5;
    anchor_bounds.last += (offsets[1] + offsets[3]) * .5;
    QPolygonF outline;
    for (const int corner : {0, 1, 3, 2}) outline << envelopeHandlePoint(*bounds, corner, offsets);
    painter.setBrush(Qt::NoBrush); painter.drawPolygon(outline);
    for (int i = bounds->first == bounds->last ? 4 : 0; i < 6; ++i) {
      const auto point = envelopeHandlePoint(*bounds, i, offsets);
      painter.setPen(accent); painter.setBrush(QColor("#242424"));
      painter.drawRect(QRectF(point.x() - (i < 4 ? 4 : 8), point.y() - 4, i < 4 ? 8 : 16, 8));
    }
    for (int i = 0; bounds->first != bounds->last && i < 3; ++i) {
      const auto point = scaleAnchorPoint(anchor_bounds, i);
      const bool hovered = i == scale_hover_anchor_;
      painter.setPen(QPen(hovered ? accent.lighter(125) : accent, hovered ? 2 : 1));
      painter.setBrush(hovered ? accent.lighter(125) : i == scale_anchor_ ? accent : QColor("#242424"));
      painter.drawEllipse(point, 9, 9);
      painter.setPen(hovered || i == scale_anchor_ ? QColor("#242424") : accent);
      painter.drawText(QRectF(point.x()-9, point.y()-9, 18, 18), Qt::AlignCenter,
          i == 0 ? QStringLiteral("L") : i == 1 ? QStringLiteral("C") : QStringLiteral("R"));
    }
    painter.restore();
  }
  if (marquee_) {
    painter.setPen(QPen(QColor("#e2b46f"), 1));
    painter.setBrush(QColor(226, 180, 111, 35)); painter.drawRect(*marquee_);
  }
}

void TimelineVisibilityTable::apply_drag(QPointF point) {
  if (!gesture_ || !gesture_->started) return;
  auto& drag = *gesture_;
  double delta = std::round(frameAt(point.x()) - frameAt(drag.press.x()));
  core::ActionResult result{true, {}};
  if (drag.cut) {
    if (delta == 0) {
      if (drag.last_frame != drag.frame) {
        result = editor_.session.cancel_transaction();
        if (result.ok) result = editor_.session.begin_transaction("Visibility Range");
        drag.last_frame = drag.frame;
        command_(result); viewport()->update();
      }
      return;
    }
    drag.last_frame = drag.frame + delta;
    const auto& scene = editor_.timeline.active_timeline();
    const double first = std::min(drag.frame, drag.last_frame), last = std::max(drag.frame, drag.last_frame);
    // Cutting to a scene edge opens that end instead of restoring an offscreen
    // outside strip that would block subsequent movement across the edge.
    const auto start = first <= scene.playback_start ? std::nullopt : std::optional{first};
    const auto end = last >= scene.playback_end ? std::nullopt : std::optional{last};
    result = editor_.timeline.set_visibility_range(drag.targets, start, end, drag.value, true);
  } else {
    core::VisibilityRegionEdit edit;
    edit.link_keys = link_keys_;
    const auto& region = drag.region;
    if (drag.part == 0) edit.offset = delta;
    if (drag.part == -1 && region.start) {
      if (region.end) delta = std::min(delta, (*region.end-*region.start-1) / (drag.symmetric ? 2 : 1));
      edit.start = *region.start + delta;
      if (drag.symmetric && region.end) edit.end = *region.end - delta;
    }
    if (drag.part == 1 && region.end) {
      if (region.start) delta = std::max(delta, (*region.start-*region.end+1) / (drag.symmetric ? 2 : 1));
      edit.end = *region.end + delta;
      if (drag.symmetric && region.start) edit.start = *region.start - delta;
    }
    result = editor_.timeline.edit_visibility_region(drag.targets, drag.frame, edit, true);
  }
  if (!result.ok) { cancelRangeDrag(); command_(result); return; }
  command_(result); viewport()->update();
}

bool TimelineVisibilityTable::visibilityEvent(QObject* watched, QEvent* event, bool space_held) {
  if (gesture_ && ((event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) ||
      (event->type() == QEvent::WindowDeactivate && watched == window()) ||
      (event->type() == QEvent::Hide && watched == this))) {
    cancelRangeDrag(); return true;
  }
  if (watched != viewport() || space_held || !isVisible()) return false;
  if (!gesture_ && drawing_lane_ && drawing_lane_->viewport_event(event)) return true;
  if (event->type() == QEvent::Leave && !gesture_) {
    hover_row_ = -1; viewport()->update(); return false;
  }
  if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove &&
      event->type() != QEvent::MouseButtonRelease && event->type() != QEvent::MouseButtonDblClick) return false;
  const auto* mouse = static_cast<QMouseEvent*>(event);
  const auto point = mouse->position();
  if (gesture_) {
    if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease) {
      gesture_->symmetric = mouse->modifiers().testFlag(Qt::AltModifier);
      if (gesture_->cut) gesture_->value = (gesture_->region.visible != gesture_->symmetric)
          ? core::Visibility::off : core::Visibility::on;
      if (!gesture_->started && (point-gesture_->press).manhattanLength() >= QApplication::startDragDistance()) {
        const auto result = editor_.session.begin_transaction(gesture_->cut ? "Visibility Range" : "Visibility Region");
        if (!result.ok) { cancelRangeDrag(); command_(result); return true; }
        gesture_->started = true;
      }
    }
    if (event->type() == QEvent::MouseMove) {
      if (gesture_->started) pointer_.offer(point);
      return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton) {
      if (gesture_->started) pointer_.flush(point);
      if (!gesture_) return true;
      const bool started = gesture_->started;
      const bool cycle = !started && gesture_->cut && gesture_->region.visible;
      const auto targets = gesture_->targets;
      const auto mode = core::visibility_at(editor_.session.document(), gesture_->owner, frameAt(gesture_->press.x())) ==
          core::Visibility::on ? core::Visibility::inherit : core::Visibility::on;
      gesture_.reset(); pointer_.discard(); viewport()->releaseMouse();
      if (started) command_(editor_.session.commit_transaction());
      else if (cycle) command_(editor_.timeline.set_visibility_strip_mode(targets, mode));
      viewport()->update(); return true;
    }
    return true;
  }
  if (drawing_lane_ && drawing_lane_->view() != 0) return false;
  const int row = rowAt(static_cast<int>(point.y()));
  if (row < 0 || row >= static_cast<int>(rows_.size())) return false;
  const auto data = rows_[static_cast<std::size_t>(row)];
  // Cel-lane gaps belong to marquee selection; only the slim strip owns visibility.
  if (!data.track && drawing_lane_ && drawing_lane_->row_height(data.owner) > 0 &&
      point.y() < rowViewportPosition(row) + rowHeight(row) - 10) return false;
  if ((!range_tool_ && data.track) || !editor_.session.document().visibility_of(data.owner)) return false;
  const double frame = frameAt(point.x());
  auto region = core::visibility_region_at(editor_.session.document(), data.owner, frame);
  int part = 0;
  // The cap belongs to its visible region even on the hidden side of a transition.
  if (!range_tool_) for (const auto& candidate : core::visibility_regions(editor_.session.document(), data.owner)) {
    if (!candidate.visible) continue;
    if (candidate.start && std::abs(point.x()-frameX(*candidate.start)) <= 9) { region = candidate; part = -1; break; }
    if (candidate.end && std::abs(point.x()-frameX(*candidate.end)) <= 9) { region = candidate; part = 1; break; }
  }
  if (event->type() == QEvent::MouseMove) {
    hover_row_ = row; hover_frame_ = std::clamp(frame, region.start.value_or(-1e9), region.end.value_or(1e9));
    hover_part_ = range_tool_ || !region.visible ? 2 : part;
    viewport()->setCursor(system_cursor(range_tool_ ? Qt::CrossCursor : !region.visible ? Qt::ArrowCursor : part ? Qt::SizeHorCursor : Qt::OpenHandCursor));
    viewport()->update(); return true;
  }
  if (event->type() != QEvent::MouseButtonPress || mouse->button() != Qt::LeftButton) return false;
  const double anchor = std::clamp(frame, region.start.value_or(-1e9),
      region.end ? *region.end-core::kAnimationKeyFrameGap : 1e9);
  command_(editor_.timeline.select_visibility_region(data.owner, anchor));
  setFocus(Qt::MouseFocusReason);
  if (!range_tool_ && (!region.visible || (!region.start && !region.end))) return true;
  if (!core::visibility_regions_editable(editor_.session.document(), data.owner)) {
    command_({false, "Enable the visibility track and use Hold before/after to edit ranges; repeated visibility can be edited as keys"});
    return true;
  }
  Gesture drag;
  drag.owner = data.owner; drag.targets = editor_.properties.animation_property_targets(core::kNodeVisibility);
  drag.region = region; drag.frame = range_tool_ ? std::round(frame) : anchor;
  drag.last_frame = drag.frame; drag.press = point; drag.part = part; drag.cut = range_tool_;
  drag.symmetric = mouse->modifiers().testFlag(Qt::AltModifier);
  const bool hide = core::visibility_at(editor_.session.document(), data.owner, frame) != core::Visibility::off;
  drag.value = (hide != drag.symmetric) ? core::Visibility::off : core::Visibility::on;
  gesture_ = std::move(drag); pointer_.begin_gesture(); viewport()->grabMouse();
  return true;
}

}  // namespace vecto::ui::windows
