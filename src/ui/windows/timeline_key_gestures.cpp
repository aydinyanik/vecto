#include "attribute_tooltips.hpp"
#include "hotkey_preferences.hpp"
#include "timeline_panel.hpp"
#include "object_manager_flow_preferences.hpp"
#include "vecto/core/property_commands.hpp"
#include "timeline_drawing_lane.hpp"
#include "timeline_marker_strip.hpp"
#include "timeline_track_delegate.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

bool TimelinePanel::key_gesture_pending() const { return key_drag_pending_ || key_marquee_pending_; }

bool TimelinePanel::key_area_event(QObject* watched, QEvent* event) {
  if (key_gesture_pending() &&
      ((event->type() == QEvent::WindowDeactivate && watched == window()) ||
       (event->type() == QEvent::Hide && (watched == this || watched == keys_))))
    cancel_key_drag();
  const bool key_focus = watched == keys_ || watched == keys_->viewport() || watched == tracks_;
  if (key_focus && event->type() == QEvent::ShortcutOverride) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo) ||
        key->key() == Qt::Key_Delete || key->key() == Qt::Key_Escape) {
      event->accept(); return true;
    }
  }
  if (key_focus && event->type() == QEvent::KeyPress) {
    if (drawing_lane_->viewport_event(event)) return true;
    auto* key = static_cast<QKeyEvent*>(event);
    if (hotkeys().held_key(QStringLiteral("NavigateKeyPan"), *key) ||
        hotkeys().held_key(QStringLiteral("NavigateKeyDolly"), *key))
      keys_->updateScaleHover({});
    if (key->key() == Qt::Key_Tab && !editor_.session.transaction_active()) {
      cancel_key_drag(); mode_->setCurrentIndex(1); return true;
    }
    if (key->key() == Qt::Key_Escape && key_gesture_pending()) { cancel_key_drag(); return true; }
    if (key->matches(QKeySequence::Undo)) { cancel_key_drag(); command(editor_.session.undo()); return true; }
    if (key->matches(QKeySequence::Redo)) { cancel_key_drag(); command(editor_.session.redo()); return true; }
    if (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace ||
        key->key() == Qt::Key_Left || key->key() == Qt::Key_Right) {
      keyPressEvent(key); return true;
    }
  }
  if (watched == keys_->viewport() && (event->type() == QEvent::Leave || event->type() == QEvent::Hide))
    keys_->updateScaleHover({});
  if (watched != keys_->viewport() || panning_ || zooming_ || scrubbing_) return false;
  if (keys_->scaleTool() && !key_gesture_pending() && !navigation_key_ && event->type() == QEvent::MouseMove &&
      keys_->updateScaleHover(static_cast<QMouseEvent*>(event)->position())) return true;
  if (event->type() == QEvent::Wheel) {
    auto* wheel = static_cast<QWheelEvent*>(event);
    if (!wheel->modifiers().testFlag(Qt::ControlModifier)) return false;
    keys_->setFrameWidth(keys_->frameWidth() * (wheel->angleDelta().y() > 0 ? 1.2 : 1 / 1.2));
    return true;
  }
  if (event->type() == QEvent::MouseButtonPress) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::RightButton && !editor_.session.transaction_active()) {
      const int row = keys_->rowAt(int(mouse->position().y()));
      if (row >= 0 && row < int(keys_->rows().size())) {
        const auto track = keys_->rows()[row].track;
        if (track && std::ranges::find(editor_.timeline.timeline_selection().tracks, *track) == editor_.timeline.timeline_selection().tracks.end())
          command(editor_.timeline.select_timeline_tracks({*track}));
      }
    }
    if (mouse->button() != Qt::LeftButton || navigation_key_ || editor_.session.transaction_active()) return false;
    const auto point = mouse->position();
    const auto cell = keys_->keyAt(point.toPoint());
    const auto refs = cell_keys(cell);
    if (refs.empty() && mouse->modifiers().testFlag(Qt::ControlModifier)) {
      const int row = keys_->rowAt(int(point.y()));
      if (row >= 0 && row < int(keys_->rows().size()) && keys_->rows()[row].track) {
        command(editor_.timeline.insert_timeline_key(*keys_->rows()[row].track, std::round(keys_->frameAt(point.x()))));
        return true;
      }
    }
    if (keys_->scaleTool()) keys_->updateScaleHover(point);
    key_scale_selection_ = keys_->scaleTool() ? keys_->selectedScaleRows() : std::nullopt;
    const auto bounds = key_scale_selection_ ? std::optional{key_scale_selection_->bounds} : std::nullopt;
    key_envelope_handle_ = keys_->envelopeHandleAt(point);
    key_scale_drag_ = bounds && (bounds->first != bounds->last || key_envelope_handle_ >= 4);
    if (key_scale_drag_) {
      const int anchor = keys_->scaleAnchorAt(point);
      if (anchor >= 0) keys_->setScaleAnchor(anchor);
      key_scale_pivot_ = std::lerp(bounds->last, bounds->first, keys_->scaleAnchor() * .5);
      key_scale_span_ = keys_->frameAt(point.x()) - key_scale_pivot_;
      if (std::abs(key_scale_span_) < 1)
        key_scale_span_ = (bounds->last - bounds->first) * (keys_->scaleAnchor() == 0 ? -1 : 1);
      key_drag_pending_ = true; key_toggle_click_ = false;
    } else if (!refs.empty()) {
      const bool selected = std::ranges::all_of(refs, [&](const auto& ref) {
        return std::ranges::find(editor_.timeline.timeline_selection().keys, ref) != editor_.timeline.timeline_selection().keys.end();
      });
      key_toggle_click_ = selected && mouse->modifiers().testFlag(Qt::ControlModifier);
      key_toggle_refs_ = refs;
      if (!selected || mouse->modifiers().testFlag(Qt::ShiftModifier))
        select_cell(cell.row(), cell.column(), mouse->modifiers());
      key_drag_pending_ = std::ranges::find(editor_.timeline.timeline_selection().keys, refs.front()) !=
          editor_.timeline.timeline_selection().keys.end();
    } else {
      key_marquee_pending_ = true; key_marquee_active_ = false;
      key_marquee_origin_ = point + key_scroll_offset();
      key_marquee_before_ = editor_.timeline.timeline_selection().keys;
      key_marquee_preview_ = key_marquee_before_;
      key_marquee_exposures_before_ = editor_.timeline.timeline_selection().exposures;
      key_marquee_exposures_preview_ = key_marquee_exposures_before_;
      key_marquee_modifiers_ = mouse->modifiers();
    }
    key_drag_origin_ = mouse->globalPosition();
    key_drag_duplicate_ = mouse->modifiers().testFlag(Qt::AltModifier) &&
        !(key_scale_drag_ && key_scale_selection_->rows.front().owner);
    keys_->setFocus();
    if (key_gesture_pending()) keys_->viewport()->grabMouse();
    return true;
  }
  if (event->type() == QEvent::MouseMove && key_gesture_pending()) {
    update_key_gesture(*static_cast<QMouseEvent*>(event)); return true;
  }
  if (event->type() == QEvent::MouseButtonRelease && key_gesture_pending()) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton) return false;
    update_key_gesture(*mouse);  // Include the final pointer sample, even without a move event.
    const bool commit = key_drag_active_, marquee = key_marquee_pending_, moved = key_marquee_active_;
    key_drag_pending_ = key_drag_active_ = key_marquee_pending_ = key_marquee_active_ = false;
    keys_->setScalePreview({}); key_scale_selection_.reset();
    keys_->setMarquee({}); keys_->viewport()->releaseMouse();
    drawing_lane_->set_marquee_preview(std::nullopt);
    if (commit) command(editor_.session.commit_transaction());
    else if (marquee) {
      if (moved) commit_key_marquee();
      else if (!key_marquee_modifiers_ && drawing_lane_->open_gap_tween_bar(mouse->position())) {
        // A click opens settings; a marquee drag above keeps its selection behavior.
      } else if (!key_marquee_modifiers_.testFlag(Qt::ShiftModifier) &&
               !key_marquee_modifiers_.testFlag(Qt::ControlModifier)) {
        const int row = keys_->rowAt(int(mouse->position().y()));
        if (row >= 0 && row < int(keys_->rows().size()) && keys_->rows()[row].track)
          command(editor_.timeline.select_timeline_tracks({*keys_->rows()[row].track}));
        else command(editor_.timeline.select_timeline_keys({}));
        scrub_at(keys_->viewport(), mouse->position().toPoint());
      }
    } else if (key_toggle_click_) {
      for (const auto& ref : key_toggle_refs_) (void)editor_.timeline.select_timeline_key(ref, core::SelectionGesture::toggle);
      command({true, {}});
    }
    key_toggle_click_ = false;
    if (keys_->scaleTool() && !navigation_key_) keys_->updateScaleHover(mouse->position());
    return true;
  }
  return false;
}

void TimelinePanel::update_key_gesture(const QMouseEvent& mouse) {
  const auto delta = mouse.globalPosition() - key_drag_origin_;
  if (key_marquee_pending_) {
    if (!key_marquee_active_ && delta.manhattanLength() < QApplication::startDragDistance()) return;
    key_marquee_active_ = true; update_key_marquee(mouse.position()); return;
  }
  if (!key_drag_active_ && delta.manhattanLength() >= QApplication::startDragDistance()) {
    const auto result = key_scale_drag_ ? begin_scale_drag() :
        editor_.timeline.begin_key_transaction(key_drag_duplicate_ ? "Duplicate Keys" : "Move Keys");
    if (!result.ok) { cancel_key_drag(); command(result); return; }
    key_drag_active_ = true;
  }
  if (!key_drag_active_) return;
  const double frames = std::clamp(std::round(delta.x() /
      keys_->frameWidth()), -1.0e9, 1.0e9);
  if (key_scale_drag_) update_scale_drag(frames);
  else command(editor_.timeline.stream_selected_key_transform(frames, 0, key_drag_duplicate_));
}

core::ActionResult TimelinePanel::begin_scale_drag() {
  const auto& selection = *key_scale_selection_;
  const std::string label = key_envelope_handle_ >= 4 ? "Stagger Tracks" : "Scale Tracks";
  if (selection.rows.front().owner) return editor_.session.begin_transaction(label);
  std::vector<core::TrackKeyRef> targets;
  for (const auto& row : selection.rows) targets.insert(targets.end(), row.keys.begin(), row.keys.end());
  return editor_.timeline.begin_key_transaction(key_drag_duplicate_ ? "Duplicate Keys" : label, targets);
}

void TimelinePanel::update_scale_drag(double frames) {
  const auto& selection = *key_scale_selection_;
  const auto& bounds = selection.bounds;
  const double span = bounds.last - bounds.first;
  std::array<double, 4> offsets{};
  if (key_envelope_handle_ >= 0) {
    if (key_envelope_handle_ < 4) {
      frames = key_envelope_handle_ % 2 ? std::max(frames, -span + 1e-6) : std::min(frames, span - 1e-6);
      offsets[key_envelope_handle_] = frames;
    } else {
      const int side = key_envelope_handle_ == 4 ? 0 : 2;
      offsets[side] = offsets[side + 1] = frames;
    }
    // Property channels of one object share its timing, regardless of row count.
    if (selection.objects.size() == 1) {
      if (key_envelope_handle_ == 0 || key_envelope_handle_ == 1 || key_envelope_handle_ == 4) {
        offsets[2] = offsets[0]; offsets[3] = offsets[1];
      } else { offsets[0] = offsets[2]; offsets[1] = offsets[3]; }
    }
  } else {
    const double scale = std::max(1e-6, 1 + frames / key_scale_span_);
    offsets[0] = offsets[2] = (bounds.first - key_scale_pivot_) * (scale - 1);
    offsets[1] = offsets[3] = (bounds.last - key_scale_pivot_) * (scale - 1);
  }
  std::vector<core::AnimationTrackRetime> transforms;
  std::vector<core::VisibilityRegionChange> regions;
  for (const auto& row : selection.rows) {
    const double rank = selection.objects.size() == 1 ? 0 :
        double(row.object_index) / double(selection.objects.size() - 1);
    const double left = std::lerp(offsets[0], offsets[2], rank);
    const double right = std::lerp(offsets[1], offsets[3], rank);
    const double scale = span > 0 ? (span + right - left) / span : 1;
    if (row.owner) {
      core::VisibilityRegionEdit edit;
      if (left == right) edit.offset = left;
      else {
        edit.start = bounds.first + (row.first - bounds.first) * scale + left;
        edit.end = bounds.first + (row.last - bounds.first) * scale + left;
      }
      edit.link_keys = keys_->linkKeys();
      regions.push_back({*row.owner, edit, row.visibility_frame});
    } else transforms.push_back({row.keys.front().track, bounds.first, scale, left});
  }
  const auto result = regions.empty() ? editor_.timeline.stream_selected_key_retime(transforms, key_drag_duplicate_) :
      editor_.timeline.edit_visibility_regions(regions, true);
  if (result.ok) keys_->setScalePreview(bounds, offsets);
  command(result);
}

void TimelinePanel::cancel_key_drag() {
  const bool cancel = key_drag_active_;
  key_drag_pending_ = key_drag_active_ = key_marquee_pending_ = key_marquee_active_ = key_toggle_click_ = false;
  keys_->setScalePreview({}); key_scale_selection_.reset();
  keys_->setMarquee({});
  drawing_lane_->set_marquee_preview(std::nullopt);
  keys_->updateScaleHover({});
  if (QWidget::mouseGrabber() == keys_->viewport()) keys_->viewport()->releaseMouse();
  if (cancel && editor_.session.transaction_active()) command(editor_.session.cancel_transaction());
  else refresh_track_selection();
}

QPointF TimelinePanel::key_scroll_offset() const {
  return {keys_->frameOffset(), double(keys_->verticalScrollBar()->value())};
}

void TimelinePanel::update_key_marquee(QPointF point) {
  const QRectF rect = QRectF(key_marquee_origin_ - key_scroll_offset(), point).normalized();
  keys_->setMarquee(rect);
  const bool toggle = key_marquee_modifiers_.testFlag(Qt::ControlModifier);
  key_marquee_preview_ = toggle || key_marquee_modifiers_.testFlag(Qt::ShiftModifier)
      ? key_marquee_before_ : std::vector<core::TrackKeyRef>{};
  for (int row = 0; row < int(keys_->rows().size()); ++row) {
    if (keys_->isRowHidden(row) || !keys_->rows()[row].track) continue;
    const double y = keys_->rowViewportPosition(row) + keys_->rowHeight(row) / 2.0;
    if (y < rect.top() || y > rect.bottom()) continue;
    const auto* track = editor_.session.document().find_container_animation_track(*keys_->rows()[row].track);
    if (!track) continue;
    for (const auto& key : track->keys) {
      // Same-cell keys share a marker at the first key's exact time.
      const int column = int(std::floor(key.frame)) - editor_.timeline.active_timeline().playback_start;
      const auto* cell = keys_->keyCell(row, column);
      if (!cell || !rect.contains(QPointF(keys_->frameX(cell->frame), y))) continue;
      const core::TrackKeyRef ref{track->id, key.id};
      const auto found = std::ranges::find(key_marquee_preview_, ref);
      if (found == key_marquee_preview_.end()) key_marquee_preview_.push_back(ref);
      else if (toggle) key_marquee_preview_.erase(found);
    }
  }
  // Exposure bars of Drawing Layer rows join the marquee like keys.
  key_marquee_exposures_preview_ = toggle || key_marquee_modifiers_.testFlag(Qt::ShiftModifier)
      ? key_marquee_exposures_before_ : std::vector<core::DrawingExposureRef>{};
  for (const auto& ref : drawing_lane_->exposures_in(rect)) {
    const auto found = std::ranges::find(key_marquee_exposures_preview_, ref);
    if (found == key_marquee_exposures_preview_.end()) key_marquee_exposures_preview_.push_back(ref);
    else if (toggle) key_marquee_exposures_preview_.erase(found);
  }
  drawing_lane_->set_marquee_preview(key_marquee_exposures_preview_);
  const QSignalBlocker block(keys_);
  keys_->clearSelection();
  for (const auto& ref : key_marquee_preview_) {
    const auto* track = editor_.session.document().find_container_animation_track(ref.track);
    if (!track) continue;
    const auto key = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
    if (key == track->keys.end()) continue;
    const int row = keys_->trackRow(ref.track);
    const int column = int(std::floor(key->frame)) - editor_.timeline.active_timeline().playback_start;
    keys_->selectKey(row, column);
  }
}

void TimelinePanel::commit_key_marquee() {
  std::vector<core::Uuid> tracks;
  for (const auto& ref : key_marquee_preview_)
    if (std::ranges::find(tracks, ref.track) == tracks.end()) tracks.push_back(ref.track);
  // Establish canonical owners once before installing the shared key selection.
  if (!tracks.empty()) {
    const auto result = editor_.timeline.select_timeline_tracks(tracks);
    if (!result.ok) { command(result); return; }
  }
  command(editor_.timeline.select_timeline_keys(key_marquee_preview_, key_marquee_exposures_preview_));
}

bool TimelinePanel::eventFilter(QObject* watched, QEvent* event) {
  if (drawing_flip_event(watched, event)) return true;
  // Ahead of the Dope Sheet's item views, which take letters for keyboard search.
  if (event->type() == QEvent::KeyPress && (watched == keys_ || watched == tracks_) && marker_key(*static_cast<QKeyEvent*>(event))) return true;
  if (scrubbing_ &&
      ((event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) ||
       (event->type() == QEvent::WindowDeactivate && watched == window()) ||
       (event->type() == QEvent::Hide && (watched == this || watched == keys_)))) {
    scrub_updates_.discard();
    scrubbing_ = false;
    scrub_to_frame(scrub_start_frame_);
    finish_scrub();
    if (event->type() == QEvent::KeyPress) return true;
  }
  // A fast drag may release before its first deferred frame is evaluated.
  if ((interactive_scrub_ || scrubbing_ || watched == overview_ || watched == curves_->canvas()) &&
      ((event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) ||
       (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) ||
       (event->type() == QEvent::WindowDeactivate && watched == window()) ||
       (event->type() == QEvent::Hide && watched == this)))
    QTimer::singleShot(0, this, [this] { finish_scrub(); });
  if (event->type() == TimelineRevealEvent::eventType()) {
    const auto& request = *static_cast<TimelineRevealEvent*>(event);
    if (&request.editor == &editor_) {
      reveal_animation_tracks(request);
      return true;
    }
  }
  if (timeline_color_event(watched, event)) return true;
  if (timeline_clipboard_event(watched, event)) return true;
  if (track_selection_event(watched, event)) return true;
  if (event->type() == QEvent::MouseButtonPress &&
      static_cast<QMouseEvent*>(event)->button() == Qt::RightButton &&
      (watched == select_tool_ || watched == scale_tool_ || watched == cut_tool_) &&
      !watched->property("hotkeyContextInstalled").toBool()) {
    set_dope_tool(0); return true;
  }
  if (key_area_navigation_event(watched, event)) return true;
  const bool control_click = watched == keys_->viewport() && event->type() == QEvent::MouseButtonPress &&
      static_cast<QMouseEvent*>(event)->modifiers().testFlag(Qt::ControlModifier);
  if (control_click && drawing_lane_->viewport_event(event)) return true;
  if (!key_gesture_pending() && (keys_->rangeDragging() || (!keys_->scaleTool() && !control_click)) &&
      keys_->visibilityEvent(watched, event, navigation_key_ != 0)) return true;
  if (key_area_event(watched, event)) return true;
  const bool timeline_surface = watched == keys_->viewport() ||
                                watched == keys_->horizontalHeader() ||
                                watched == keys_->horizontalHeader()->viewport() ||
                                watched == playhead_handle_;
  if (watched == keys_ && event->type() == QEvent::Resize) {
    playhead_->setGeometry(keys_->rect());
    position_playhead();
  }
  if (timeline_surface && (event->type() == QEvent::MouseButtonPress ||
                           event->type() == QEvent::MouseMove ||
                           event->type() == QEvent::MouseButtonRelease)) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    const bool header = watched == keys_->horizontalHeader() || watched == keys_->horizontalHeader()->viewport();
    const bool handle = watched == playhead_handle_;
    const double local_playhead = playhead_column_ < 0 ? -1000 : keys_->frameX(editor_.timeline.current_edit_frame());
    const QPoint scrub_position = handle
        ? keys_->viewport()->mapFromGlobal(mouse->globalPosition().toPoint())
        : mouse->position().toPoint();
    QObject* scrub_surface = header ? keys_->horizontalHeader() : handle ? keys_->viewport() : watched;
    if (event->type() == QEvent::MouseButtonPress &&
        mouse->button() == Qt::LeftButton && !navigation_key_ &&
        (handle || header ||
         std::abs(mouse->position().x() - local_playhead) <= 12.0)) {
      scrub_updates_.begin_gesture();
      scrub_start_frame_ = editor_.timeline.current_frame();
      scrubbing_ = true;
      scrub_at(scrub_surface, scrub_position);
      return true;
    }
    if (event->type() == QEvent::MouseMove && scrubbing_) {
      // Each GUI turn evaluates only the newest position, never a backlog of frames.
      scrub_updates_.offer(scrub_position);
      return true;
    }
    if (event->type() == QEvent::MouseMove && !navigation_key_) {
      const bool over_playhead =
          std::abs(mouse->position().x() - local_playhead) <= 12.0;
      if (handle)
        playhead_handle_->setCursor(system_cursor(Qt::SizeHorCursor));
      else if (header)
        keys_->horizontalHeader()->setCursor(system_cursor(
            over_playhead ? Qt::SizeHorCursor : Qt::ArrowCursor));
      else
        keys_->viewport()->setCursor(system_cursor(
            over_playhead ? Qt::SizeHorCursor : Qt::ArrowCursor));
    }
    if (event->type() == QEvent::MouseButtonRelease && scrubbing_ &&
        mouse->button() == Qt::LeftButton) {
      scrub_updates_.flush(scrub_position);
      scrub_updates_.discard();
      scrubbing_ = false;
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void TimelinePanel::rebuild_tracks(QJsonObject* section_timings) {
  QElapsedTimer section_timer;
  if (section_timings) section_timer.start();
  const auto section = [&](const char* name) {
    if (!section_timings) return;
    section_timings->insert(QString::fromLatin1(name), section_timer.nsecsElapsed() / 1e6);
    section_timer.restart();
  };
  ++structural_rebuild_count_;
  remember_track_model();
  QSignalBlocker track_block(tracks_), key_block(keys_);
  std::unordered_map<std::string,bool> expanded;
  for (QTreeWidgetItemIterator it(tracks_); *it; ++it) {
    const auto owner = (*it)->data(0, Qt::UserRole+1).toString().toStdString();
    if (!owner.empty()) expanded.emplace(owner, (*it)->isExpanded());
  }
  tracks_->clear();
  if (dopeSheetActive()) keys_->keyModel().clearContents();
  section("transport_tracks_clear");
  const auto visible = editor_.timeline.visible_animation_tracks();
  section("transport_tracks_query");
  const auto& timeline = editor_.timeline.active_timeline();
  const auto columns64 = static_cast<std::int64_t>(timeline.playback_end) -
                         timeline.playback_start + 1;
  const int columns = static_cast<int>(std::min<std::int64_t>(columns64, 10000));
  if (dopeSheetActive()) {
    keys_->keyModel().setColumnCount(columns);
    keys_->keyModel().setFirstFrame(timeline.playback_start);
    playhead_column_ = editor_.timeline.current_edit_frame() - timeline.playback_start;
    playhead_->setColumn(playhead_column_);
    playhead_handle_->setFrame(editor_.timeline.current_edit_frame());
    position_playhead();
  }
  section("transport_tracks_table_shape");
  tracks_->setHeaderLabel(QString{});
  // Labels only need descriptors for visible track IDs. Keep the shared query's
  // selection eligibility and dynamic descriptors without sampling other families.
  std::vector<std::string_view> property_prefixes;
  property_prefixes.reserve(visible.size());
  for (const auto* track : visible) {
    if (std::ranges::find(property_prefixes, track->property) == property_prefixes.end())
      property_prefixes.push_back(track->property);
  }
  const auto descriptors = editor_.properties.common_properties({}, property_prefixes);
  section("transport_tracks_descriptors");
  const auto& document = editor_.session.document();
  std::unordered_map<std::string, QTreeWidgetItem*> owners;
  const auto ensure_owner = [&](auto&& self, const core::Uuid& id) -> QTreeWidgetItem* {
    if (const auto found = owners.find(id.text()); found != owners.end()) return found->second;
    // An animation layer is a row beneath its root, not a node.
    if (const auto* layer = document.find_animation_layer(id)) {
      auto* row = new QTreeWidgetItem(self(self, layer->root), {QString::fromStdString(layer->name)});
      row->setData(0, Qt::UserRole+1, QString::fromStdString(id.text()));
      row->setData(0, kTimelineLayerRole, QString::fromStdString(id.text()));
      row->setData(0, Qt::AccessibleTextRole, "Animation layer " + QString::fromStdString(layer->name));
      row->setExpanded(expanded.contains(id.text()) ? expanded.at(id.text()) : true);
      owners.emplace(id.text(), row);
      return row;
    }
    // A clip is a row beneath its root, like a layer: its Blend tracks, and its source while edited.
    if (const auto* clip = document.find_animation_clip(id)) {
      const auto name = QString::fromStdString(core::animation_clip_name(document, *clip));
      const bool source = editor_.timeline.source_edit_clip() == clip->id;
      auto* row = new QTreeWidgetItem(self(self, clip->root), {(source ? QStringLiteral("Source · ")
                                                                       : QStringLiteral("Clip · ")) + name});
      row->setData(0, Qt::UserRole+1, QString::fromStdString(id.text()));
      row->setData(0, Qt::AccessibleTextRole, "Clip source " + name);
      row->setExpanded(true);
      owners.emplace(id.text(), row);
      return row;
    }
    QTreeWidgetItem* parent{};
    if (const auto ancestor = document.parent_of(id); drawing_views_->properties() && ancestor && *ancestor != editor_.session.active_artboard_id())
      parent = self(self, *ancestor);
    const auto name = document.name_of(id);
    const QString label = document.appearance.find_style_definition(id) ? QStringLiteral("Shared Style / FX") :
        QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
    auto* owner = parent ? new QTreeWidgetItem(parent, {label}) : new QTreeWidgetItem(tracks_, {label});
    owner->setData(0, Qt::UserRole+1, QString::fromStdString(id.text()));
    owner->setData(0, Qt::AccessibleTextRole, "Object " + label);
    QPixmap swatch(10,10); swatch.fill(timeline_object_color(id)); owner->setIcon(0,QIcon(swatch));
    owner->setExpanded(expanded.contains(id.text()) ? expanded.at(id.text()) : true);
    owners.emplace(id.text(), owner); return owner;
  };
  if (!animated_only_ || !drawing_views_->properties()) {
    const auto visit = [&](auto&& self, const core::Uuid& id) -> void {
      bool in_scope = editor_.timeline.timeline_filter() == core::TimelineFilter::document ||
          std::ranges::find(editor_.session.selection().ordered,id) != editor_.session.selection().ordered.end();
      if (!in_scope && !drawing_views_->properties()) for (const auto& selected : editor_.session.selection().ordered) {
        auto ancestor = document.parent_of(selected);
        while (ancestor && *ancestor != editor_.session.active_artboard_id()) {
          if (*ancestor == id) { in_scope = true; break; }
          ancestor = document.parent_of(*ancestor);
        }
      }
      if (in_scope && drawing_views_->includes(id)) ensure_owner(ensure_owner,id);
      if (const auto* children = document.children_of(id)) for (const auto& child : display_siblings(*children)) self(self,child);
    };
    if (const auto* board = document.find_artboard(editor_.session.active_artboard_id()))
      for (const auto& child : display_siblings(board->children)) visit(visit,child);
  }
  for (const auto* track : visible) {
    if (!drawing_views_->properties()) continue;
    if (document.swatches.find_swatch(track->owner) || document.surface_materials.find(track->owner)) continue;  // Swatch rows below.
    // A layer's tracks sit under its row, not under the object they move.
    const auto* holder = document.animation_layer_holding_track(track->id);
    const auto* edited_clip = core::animation_source_holding_track(document, track->id)
        ? core::animation_clip_source_edit(document) : nullptr;
    auto* owner = ensure_owner(ensure_owner, edited_clip ? edited_clip->id : holder ? holder->id : track->owner);
    const auto descriptor = std::ranges::find(descriptors, track->property, &core::PropertyDescriptor::id);
    QString label = QString::fromStdString(descriptor != descriptors.end()
        ? descriptor->label : track->property);
    if (const auto component=component_track_label(editor_.session.document(),*track); !component.isEmpty()) label=component;
    label.replace(QLatin1Char('.'), QLatin1Char(' '));
    label.replace(QLatin1Char('_'), QLatin1Char(' '));
    // A layer can hold keys for objects inside its root, so name the object when it differs.
    if ((holder && track->owner != holder->root) || edited_clip) {
      const auto object = document.name_of(track->owner);
      label = QString::fromUtf8(object.data(), static_cast<qsizetype>(object.size())) + QStringLiteral(" · ") + label;
    }
    auto* property = new QTreeWidgetItem(owner, {
        label +
        (track->enabled ? QString{} : QStringLiteral("  (disabled)"))});
    property->setData(0, Qt::UserRole, QString::fromStdString(track->id.text()));
    property->setData(0, Qt::AccessibleTextRole,
        QStringLiteral("Animation track %1")
            .arg(label));
    property->setToolTip(0,QString::fromStdString(track->property));
    property->setSelected(std::ranges::find(editor_.timeline.timeline_selection().tracks, track->id) !=
                          editor_.timeline.timeline_selection().tracks.end());
  }
  if (drawing_views_->properties())
    for (const auto* layer : editor_.timeline.visible_animation_layers()) (void)ensure_owner(ensure_owner, layer->id);
  // Linked swatch rows first, then the Swatches row (shown only when needed).
  const auto swatch_rows = drawing_views_->properties() ? swatch_track_rows() : decltype(swatch_track_rows()){};
  for (const auto& row : swatch_rows)
    if (!row.owner.text().empty()) add_swatch_track_item(*ensure_owner(ensure_owner, row.owner), row);
  QTreeWidgetItem* swatches_row{};
  QTreeWidgetItem* materials_row{};
  for (const auto& row : swatch_rows) {
    if (!row.owner.text().empty()) continue;
    if(row.material) {
      if(!materials_row) {
        materials_row=new QTreeWidgetItem(tracks_,{QStringLiteral("Materials")});
        materials_row->setData(0,Qt::AccessibleTextRole,QStringLiteral("Materials"));
        materials_row->setToolTip(0,attribute_tooltip(QStringLiteral("surface_material.unused_tracks")));
        materials_row->setExpanded(true);
      }
      add_swatch_track_item(*materials_row,row);continue;
    }
    if (!swatches_row) {
      swatches_row = new QTreeWidgetItem(tracks_, {QStringLiteral("Swatches")});
      swatches_row->setData(0, Qt::AccessibleTextRole, QStringLiteral("Swatches"));
      swatches_row->setToolTip(0, QStringLiteral("Animated swatches with no users"));
      swatches_row->setExpanded(true);
    }
    add_swatch_track_item(*swatches_row, row);
  }
  std::vector<TimelineObjectRow> rows;
  bool uniform = true;
  for (QTreeWidgetItemIterator it(tracks_); *it; ++it) {
    auto* item = *it;
    item->setData(0,Qt::UserRole+2,static_cast<int>(rows.size()));
    const core::Uuid track_id{item->data(0,Qt::UserRole).toString().toStdString()};
    const auto* track = document.find_container_animation_track(track_id);
    rows.push_back({track ? track->owner : core::Uuid{item->data(0,Qt::UserRole+1).toString().toStdString()},
        track ? std::optional{track_id} : std::nullopt});
    // Drawing Layer rows are taller so their exposure bars can show thumbnails.
    const int height = track ? 0 : drawing_lane_->row_height(rows.back().owner);
    item->setData(0, kTimelineRowHeightRole, height > 0 ? QVariant(height) : QVariant());
    uniform &= height <= 0 || height == 24;
  }
  tracks_->setUniformRowHeights(uniform);
  keys_->setRows(std::move(rows));
  rebuild_layer_rows();
  if (dopeSheetActive()) {
    keys_->keyModel().setRowCount(static_cast<int>(keys_->rows().size()));
    for (int row = 0; row < keys_->rowCount(); ++row) {
      const auto& data = keys_->rows()[static_cast<std::size_t>(row)];
      const int height = data.track ? 0 : drawing_lane_->row_height(data.owner);
      keys_->setRowHeight(row, height > 0 ? height : 24); keys_->setRowHidden(row,false);
      if (data.track) populate_key_row(row,*document.find_container_animation_track(*data.track),columns);
    }
    sync_visibility_rows();
  }
  if (owners.empty()) tracks_->setHeaderLabel(animated_only_ ? "No animated objects" : "No objects in scope");
  refresh_track_selection();
  section("transport_tracks_populate");
}

void TimelinePanel::populate_key_row(int row, const core::AnimationTrack& track, int columns) {
  const auto& selection = editor_.timeline.timeline_selection().keys;
  const auto start = editor_.timeline.active_timeline().playback_start;
  std::vector<TimelineKeyCell> cells;
  std::vector<int> selected;
  for (std::size_t key_index = 0; key_index < track.keys.size(); ++key_index) {
    const auto& key = track.keys[key_index];
    const auto column64 = static_cast<std::int64_t>(std::floor(key.frame)) - start;
    if (column64 < 0 || column64 >= columns) continue;
    const int column = static_cast<int>(column64);
    // Keys are ordered by time, so same-frame keys meet at the back.
    auto cell = std::ranges::find(cells.rbegin(), cells.rend(), column, &TimelineKeyCell::column);
    if (cell == cells.rend()) {
      cells.push_back({column, key.frame, keyframe_marker(track, key_index), key.interpolation, {key.id}, {key.frame}});
    } else {
      cell->keys.push_back(key.id);
      cell->frames.push_back(key.frame);
    }
    if (std::ranges::find(selection, core::TrackKeyRef{track.id, key.id}) != selection.end()) selected.push_back(column);
  }
  std::ranges::stable_sort(cells, {}, &TimelineKeyCell::column);
  // Selection belongs to cell positions: a refilled row starts unselected.
  if (columns > 0) keys_->selectionModel()->select(QItemSelection(keys_->model()->index(row, 0),
      keys_->model()->index(row, columns - 1)), QItemSelectionModel::Deselect);
  keys_->keyModel().setRowKeys(row, track.id, animation_channel_color(track.property), std::move(cells));
  for (const int column : selected) keys_->selectKey(row, column);
}

auto TimelinePanel::track_model_content() const -> TrackModelContent {
  TrackModelContent result;
  const auto& document = editor_.session.document();
  std::unordered_set<std::string> owners;
  const auto ensure_owner = [&](auto&& self, const core::Uuid& id) -> void {
    if (!owners.insert(id.text()).second) return;
    if (const auto* layer = document.find_animation_layer(id)) {
      self(self, layer->root);
      result.owners.push_back({id, layer->root, QString::fromStdString(layer->name)});
      return;
    }
    auto parent = document.parent_of(id);
    if (parent == editor_.session.active_artboard_id()) parent.reset();
    if (parent) self(self, *parent);
    const auto name = document.name_of(id);
    result.owners.push_back({id, parent, document.appearance.find_style_definition(id)
        ? QStringLiteral("Shared Style / FX")
        : QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()))});
  };
  if (!animated_only_ || !drawing_views_->properties()) {
    const bool whole_document = editor_.timeline.timeline_filter() == core::TimelineFilter::document;
    // One lookup per node: scanning the selection for every node made a large
    // selection quadratic.
    std::unordered_set<core::Uuid> selected;
    if (!whole_document) {
      const auto& ordered = editor_.session.selection().ordered;
      selected.insert(ordered.begin(), ordered.end());
    }
    const auto visit = [&](auto&& self, const core::Uuid& id) -> void {
      if (whole_document || selected.contains(id)) ensure_owner(ensure_owner, id);
      if (const auto* children = document.children_of(id))
        for (const auto& child : display_siblings(*children)) self(self, child);
    };
    if (const auto* board = document.find_artboard(editor_.session.active_artboard_id()))
      for (const auto& child : display_siblings(board->children)) visit(visit, child);
  }
  if (drawing_views_->properties())
    for (const auto* layer : editor_.timeline.visible_animation_layers()) ensure_owner(ensure_owner, layer->id);
  const auto& remembered = track_model_content_.tracks;
  for (const auto* track : editor_.timeline.visible_animation_tracks()) {
    if (document.swatches.find_swatch(track->owner) || document.surface_materials.find(track->owner)) continue;
    const auto* holder = document.animation_layer_holding_track(track->id);
    ensure_owner(ensure_owner, holder ? holder->id : track->owner);
    const auto row = result.tracks.size();
    auto copy = row < remembered.size() && *remembered[row].track == *track
        ? remembered[row].track : std::make_shared<const core::AnimationTrack>(*track);
    result.tracks.push_back({std::move(copy), component_track_label(document, *track)});
  }
  result.swatch_rows = swatch_track_rows();
  for (const auto& row : result.swatch_rows)
    if (!row.owner.text().empty()) ensure_owner(ensure_owner, row.owner);
  return result;
}

bool TimelinePanel::track_model_changed(bool ignore_tangent_revision,
                                        std::optional<TrackModelContent>* changed_content) {
  const auto& timeline = editor_.timeline.active_timeline();
  if (!track_model_valid_ || track_model_session_ != editor_.session.document_session_generation() ||
      track_model_artboard_ != editor_.session.active_artboard_id() ||
      track_model_filter_ != editor_.timeline.timeline_filter() ||
      (editor_.timeline.timeline_filter() == core::TimelineFilter::selection &&
       track_model_object_selection_ != editor_.session.selection().ordered) ||
      track_model_start_ != timeline.playback_start || track_model_end_ != timeline.playback_end)
    return true;
  if (ignore_tangent_revision || track_model_document_revision_ == editor_.session.document().mutation_revision())
    return false;
  auto content = track_model_content();
  const bool changed = track_model_content_ != content;
  if (!changed) track_model_document_revision_ = editor_.session.document().mutation_revision();
  else if (changed_content) *changed_content = std::move(content);
  return changed;
}

bool TimelinePanel::update_key_rows(TrackModelContent content) {
  const auto& old = track_model_content_;
  if (content.owners != old.owners || content.swatch_rows != old.swatch_rows ||
      content.tracks.size() != old.tracks.size())
    return false;
  std::vector<std::pair<int, std::size_t>> changed;  // Dope-sheet row, track index.
  for (std::size_t index = 0; index < content.tracks.size(); ++index) {
    const auto &before = old.tracks[index], &after = content.tracks[index];
    if (before.track->id != after.track->id || before.track->owner != after.track->owner ||
        before.track->property != after.track->property || before.track->enabled != after.track->enabled ||
        before.component_label != after.component_label)
      return false;
    if (before == after) continue;
    const int row = keys_->trackRow(after.track->id);
    if (row < 0) return false;
    changed.emplace_back(row, index);
  }
  if (dopeSheetActive()) {
    const QSignalBlocker key_block(keys_);
    for (const auto& [row, index] : changed) populate_key_row(row, *content.tracks[index].track, keys_->columnCount());
    sync_visibility_rows();
    keys_->viewport()->update();
  }
  const bool selection_changed = track_model_timeline_selection_ != editor_.timeline.timeline_selection();
  remember_track_model(std::move(content));
  if (selection_changed) refresh_track_selection();
  return true;
}

void TimelinePanel::remember_track_model(std::optional<TrackModelContent> content) {
  const auto& timeline = editor_.timeline.active_timeline();
  track_model_valid_ = true;
  track_model_session_ = editor_.session.document_session_generation();
  track_model_document_revision_ = editor_.session.document().mutation_revision();
  track_model_artboard_ = editor_.session.active_artboard_id();
  track_model_filter_ = editor_.timeline.timeline_filter();
  track_model_object_selection_ = editor_.session.selection().ordered;
  track_model_timeline_selection_ = editor_.timeline.timeline_selection();
  track_model_start_ = timeline.playback_start;
  track_model_end_ = timeline.playback_end;
  track_model_content_ = content ? std::move(*content) : track_model_content();
}

void TimelinePanel::reveal_animation_tracks(const TimelineRevealEvent& request) {
  mode_->setCurrentIndex(request.curves ? 1 : 0);
  if (expandRequested) expandRequested();
  else setExpanded(true);
  // Navigation also finishes a different inspector field that retained focus
  // while this field's context menu was open.
  if (request.curves) curves_->canvas()->setFocus(Qt::OtherFocusReason);
  else keys_->setFocus(Qt::OtherFocusReason);
  if (editor_.session.transaction_active()) {
    command({false, "Finish the active gesture first"});
    return;
  }
  std::vector<core::Uuid> tracks;
  std::vector<core::TrackKeyRef> keys;
  for (const auto& address : request.addresses) {
    const auto* track = editor_.session.document().find_container_animation_track(address.owner, address.property);
    if (!track || track->keys.empty() ||
        (request.curves && track->value_type != core::AnimationValueType::number) ||
        std::ranges::find(tracks, track->id) != tracks.end()) continue;
    tracks.push_back(track->id);
    const auto nearest = std::ranges::min_element(track->keys, {}, [&](const core::AnimationKey& key) {
      return std::abs(static_cast<double>(key.frame) - editor_.timeline.current_edit_frame());
    });
    keys.push_back({track->id, nearest->id});
  }
  if (tracks.empty()) return;
  auto result = editor_.timeline.select_timeline_tracks(tracks);
  if (result.ok) result = editor_.timeline.select_timeline_keys(keys);
  if (result.ok) result = editor_.timeline.set_timeline_filter(core::TimelineFilter::selection);
  if (!result.ok) { command(result); return; }

  track_selection_pending_ = false;
  command(result);
  refresh();
  for (QTreeWidgetItemIterator it(tracks_); *it; ++it) {
    if ((*it)->data(0, Qt::UserRole).toString() != QString::fromStdString(keys.back().track.text())) continue;
    for (auto* parent = (*it)->parent(); parent; parent = parent->parent()) parent->setExpanded(true);
    tracks_->scrollToItem(*it, QAbstractItemView::PositionAtCenter);
    break;
  }
  if (request.curves) {
    curves_->canvas()->frameSelection();
    curves_->canvas()->setFocus(Qt::OtherFocusReason);
  } else {
    for (const auto& cell : keys_->selectedKeys()) {
      if (keys_->keyModel().track(cell.row()) != keys.back().track) continue;
      keys_->scrollTo(cell, QAbstractItemView::PositionAtCenter);
      break;
    }
    keys_->setFocus(Qt::OtherFocusReason);
  }
}

// Hold NavigateKeyPan (1) or NavigateKeyDolly (2) over the key area and left-drag
// to pan or zoom time, as in the canvas and the F-curve editor; middle-drag pans.
bool TimelinePanel::key_area_navigation_event(QObject* watched, QEvent* event) {
  const auto set_cursors = [this](Qt::CursorShape area, Qt::CursorShape handle) {
    keys_->viewport()->setCursor(system_cursor(area));
    keys_->horizontalHeader()->setCursor(system_cursor(area));
    playhead_handle_->setCursor(system_cursor(handle));
  };
  const auto idle_cursors = [this, set_cursors] {
    if (navigation_key_) {
      set_cursors(Qt::OpenHandCursor, Qt::OpenHandCursor);
      return;
    }
    keys_->viewport()->unsetCursor();
    keys_->horizontalHeader()->unsetCursor();
    playhead_handle_->setCursor(system_cursor(Qt::SizeHorCursor));
  };
  if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (event->type() == QEvent::KeyRelease) {
      if (!navigation_key_ || key->key() != navigation_key_) return false;
      if (!key->isAutoRepeat()) {
        navigation_key_ = 0;
        if (!panning_ && !zooming_) idle_cursors();
      }
      return true;
    }
    if (!hotkeys().held_key(QStringLiteral("NavigateKeyPan"), *key) &&
        !hotkeys().held_key(QStringLiteral("NavigateKeyDolly"), *key))
      return false;
    if (!keys_->underMouse() && !keys_->horizontalHeader()->underMouse()) return false;
    if (!key->isAutoRepeat()) {
      navigation_key_ = key->key();
      if (!panning_ && !zooming_) idle_cursors();
    }
    return true;
  }
  const bool surface = watched == keys_->viewport() || watched == keys_->horizontalHeader() ||
                       watched == keys_->horizontalHeader()->viewport() || watched == playhead_handle_;
  if (!surface) return false;
  if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove &&
      event->type() != QEvent::MouseButtonRelease)
    return false;
  const auto* mouse = static_cast<QMouseEvent*>(event);
  const QPoint global = mouse->globalPosition().toPoint();
  if (event->type() == QEvent::MouseButtonPress) {
    if (panning_ || zooming_) return true;
    const bool held_left = mouse->button() == Qt::LeftButton && navigation_key_;
    if (mouse->button() != Qt::MiddleButton && !held_left) return false;
    // The marker strip on the ruler takes middle presses on a marker (move, resize).
    if (!held_left && marker_strip_->takes_middle_press(mouse->globalPosition())) return false;
    navigation_button_ = mouse->button();
    pan_origin_ = global;
    if (held_left && navigation_key_ == hotkeys().binding(QStringLiteral("NavigateKeyDolly")).key) {
      zooming_ = true;
      zoom_frame_width_ = keys_->frameWidth();
      zoom_anchor_x_ = keys_->viewport()->mapFromGlobal(global).x();
      zoom_anchor_frame_ = keys_->frameAt(zoom_anchor_x_);
      set_cursors(Qt::SizeHorCursor, Qt::SizeHorCursor);
      return true;
    }
    panning_ = true;
    pan_horizontal_ = keys_->horizontalScrollBar()->value();
    pan_vertical_ = keys_->verticalScrollBar()->value();
    set_cursors(Qt::ClosedHandCursor, Qt::ClosedHandCursor);
    return true;
  }
  if (!panning_ && !zooming_) return false;
  if (event->type() == QEvent::MouseMove) {
    const QPoint delta = global - pan_origin_;
    if (panning_) {
      keys_->horizontalScrollBar()->setValue(pan_horizontal_ - delta.x());
      keys_->verticalScrollBar()->setValue(pan_vertical_ - delta.y());
      return true;
    }
    // Right or up zooms in; the frame under the pressed point stays in place.
    keys_->setFrameWidth(zoom_frame_width_ * std::exp((delta.x() - delta.y()) * 0.01));
    const double drift = keys_->frameX(zoom_anchor_frame_) - zoom_anchor_x_;
    auto* scroll = keys_->horizontalScrollBar();
    scroll->setValue(scroll->value() + static_cast<int>(std::lround(drift)));
    return true;
  }
  if (mouse->button() != navigation_button_) return true;
  panning_ = zooming_ = false;
  idle_cursors();
  return true;
}

}  // namespace vecto::ui::windows
