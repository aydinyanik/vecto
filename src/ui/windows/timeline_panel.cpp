#include "timeline_editor_docks.hpp"
#include "timeline_panel.hpp"
#include "attribute_help.hpp"
#include "timeline_hotkeys.hpp"
#include "mix_clip_light.hpp"
#include "object_manager_flow_preferences.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/hierarchy_commands.hpp"

#include <algorithm>
#include <iterator>
#include "timeline_drawing_lane.hpp"
#include "mouth_chart_bar.hpp"
#include "timeline_marker_strip.hpp"
#include "xsheet_view.hpp"
#include "storyboard_view.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "hotkey_preferences.hpp"
#include "idle_prebuilder.hpp"

namespace vecto::ui::windows {

TimelinePanel::TimelinePanel(core::EditorServices& editor, std::function<void()> changed,
              std::function<void()> playback_frame_changed,
              std::function<void(QString)> error, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      playback_frame_changed_(std::move(playback_frame_changed)),
      error_(std::move(error)),
      scrub_updates_(this, [this](QPointF point) {
        if (scrubbing_) scrub_at(keys_->viewport(), point.toPoint());
      }) {
  connect(&object_manager_flow_preferences(), &ObjectManagerFlowPreferences::changed, this, [this] {
    track_model_valid_ = false;
    rebuild_tracks();
  });
  (void)editor_.timeline.set_loop_playback(
      QSettings().value(QStringLiteral("animation/loopPlayback"), true).toBool());
  setObjectName(QStringLiteral("timelinePanel"));
  setAccessibleName(QStringLiteral("Timeline, F-curve and Node Graph editor"));
  setFocusPolicy(Qt::StrongFocus);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  overview_ = new TimelineOverview(editor_, [this](const core::ActionResult& result) { command(result); }, this);
  overview_->particleReplay = [this] { return particleReplay ? particleReplay() : std::pair<std::uint64_t,std::uint64_t>{}; };
  overview_->scrubFrame = [this](std::int32_t frame) { scrub_to_frame(frame, true); };
  layout->addWidget(overview_);
  auto* transport = new QWidget(this);
  transport->setObjectName(QStringLiteral("timelineTransport"));
  transport->setProperty("hotkeyCategory", QStringLiteral("Playback"));
  auto* row = new QGridLayout(transport);
  row->setContentsMargins(4, 3, 6, 3);
  row->setHorizontalSpacing(8);
  auto* left = new QWidget(transport);
  auto* left_row = new QHBoxLayout(left);
  left_row->setContentsMargins(0, 0, 0, 0);
  left_row->setSpacing(4);
  range_ = new TimelinePowerSlider(editor_, [this](const core::ActionResult& result) { command(result); }, left);
  fps_preset_ = new QComboBox(left);
  fps_preset_->setObjectName(QStringLiteral("timelineFpsPreset"));
  populate_fps_presets(*fps_preset_);
  fps_preset_->setMinimumWidth(118);
  fps_ = new ui::ScrubbableDoubleSpinBox(left);
  fps_->setCompactLayout(true);
  fps_->setDefaultValue(core::TimelineIntent{}.fps);
  fps_->setObjectName(QStringLiteral("timelineFps"));
  fps_->setAccessibleName(QStringLiteral("Active artboard frames per second"));
  fps_->setPrefix(QStringLiteral("FPS"));
  fps_->setRange(1.0, 240.0); fps_->setDecimals(3); fps_->setFixedWidth(86);
  interpolation_ = new QComboBox(left);
  interpolation_->setObjectName(QStringLiteral("timelineDefaultInterpolation"));
  interpolation_->setAccessibleName(QStringLiteral("Default key interpolation"));
  interpolation_->addItems({QStringLiteral("Spline"), QStringLiteral("Linear"),
                            QStringLiteral("Step")});
  interpolation_->setFixedWidth(94);
  left_row->addWidget(range_, 1);
  left_row->addWidget(interpolation_);


  auto* center = new QWidget(transport);
  auto* center_row = new QHBoxLayout(center);
  center_row->setContentsMargins(0, 0, 0, 0);
  center_row->setSpacing(3);
  rewind_ = icon_button(u"rewind", QStringLiteral("Go to playback start"), center);
  previous_key_ = icon_button(u"skip-back", QStringLiteral("Previous keyframe"), center);
  previous_ = icon_button(u"step-back", QStringLiteral("Previous frame"), center);
  play_ = icon_button(u"play", QStringLiteral("Play animation. Hold its hotkey (Space) to preview: on release "
                                              "the playhead returns to where playback started."), center);
  play_->setObjectName(QStringLiteral("timelinePlay"));
  next_ = icon_button(u"step-forward", QStringLiteral("Next frame"), center);
  next_key_ = icon_button(u"skip-forward", QStringLiteral("Next keyframe"), center);
  fast_forward_ = icon_button(
      u"fast-forward", QStringLiteral("Go to playback end"), center);
  for (auto* control : {rewind_, previous_key_, previous_, play_, next_,
                        next_key_, fast_forward_})
    center_row->addWidget(control);

  auto* prs = new QWidget(center);
  prs->setObjectName(QStringLiteral("timelineKeyGroups"));
  prs->setObjectName(QStringLiteral("timelinePrsGroup"));
  prs->setAccessibleName(QStringLiteral("Transform key groups"));
  auto* prs_row = new QHBoxLayout(prs);
  prs_row->setContentsMargins(0, 0, 0, 0);
  prs_row->setSpacing(0);
  position_ = group_checkbox(QStringLiteral("P"), QStringLiteral("Position"), SegmentedCheckBox::Edge::left, prs);
  rotation_ = group_checkbox(QStringLiteral("R"), QStringLiteral("Rotation"), SegmentedCheckBox::Edge::middle, prs);
  scale_ = group_checkbox(QStringLiteral("S"), QStringLiteral("Scale"), SegmentedCheckBox::Edge::right, prs);
  for (auto* control : {position_, rotation_, scale_}) prs_row->addWidget(control);
  center_row->addWidget(prs);
  auto* set_key = button(QStringLiteral("Set Key"), QStringLiteral("Set keys for the active tool"), center);
  set_key->setObjectName(QStringLiteral("timelineSetKey"));
  set_key->setToolTip(QStringLiteral("Node: selected points and handles; Corner: selected radii; Transform: checked P/R/S groups"));
  center_row->addWidget(set_key);
  auto* editorial_audio=icon_button(u"volume-2",QStringLiteral("Editorial audio"),center);
  center_row->addWidget(editorial_audio);
  auto* mix_light=new MixClipLight(center);
  center_row->addWidget(mix_light);
  new EditorialTimelinePreview(editor_,editorial_audio,error_,mix_light);
  // Both surfaces share state and the same command; PRS remains non-exclusive.
  center->setContextMenuPolicy(Qt::ActionsContextMenu);
  center->setFocusPolicy(Qt::StrongFocus);
  for (auto* control : {position_, rotation_, scale_}) {
    auto* action = new QAction(control->accessibleName(), center);
    action->setCheckable(true);
    action->setChecked(control->isChecked());
    connect(action, &QAction::toggled, control, &QCheckBox::setChecked);
    connect(control, &QCheckBox::toggled, action, &QAction::setChecked);
    center->addAction(action);
  }
  auto* set_key_action = new QAction(QStringLiteral("Set keys for the active tool"), center);
  connect(set_key_action, &QAction::triggered, set_key, &QPushButton::click);
  center->addAction(set_key_action);
  auto_key_ = button(QStringLiteral("● Auto Key"),
                     QStringLiteral("Automatically key edited properties at the current frame"), center);
  auto_key_->setCheckable(true);
  loop_ = icon_button(u"repeat", QStringLiteral("Loop playback"), center);
  loop_->setObjectName(QStringLiteral("timelineLoop"));
  loop_->setCheckable(true);
  auto* right = new QWidget(transport);
  auto* right_row = new QHBoxLayout(right);
  right_row->setContentsMargins(0, 0, 0, 0);
  right_row->setSpacing(4);
  center_row->addWidget(auto_key_); center_row->addWidget(loop_);
  record_target_ = button(QStringLiteral("Keys: Base"), QString{}, center);
  record_target_->setObjectName(QStringLiteral("timelineRecordTarget"));
  bind_attribute_help(record_target_, QStringLiteral("animation.layer.record_target"));
  add_layer_ = button(QStringLiteral("+ Layer"), QString{}, center);
  add_layer_->setObjectName(QStringLiteral("timelineAddLayer"));
  bind_attribute_help(add_layer_, QStringLiteral("animation.layer.add"));
  // Shown while Edit Source has a clip's source open; clicking it goes back.
  source_back_ = button(QString{}, QString{}, center);
  source_back_->setObjectName(QStringLiteral("timelineSourceBack"));
  bind_attribute_help(source_back_, QStringLiteral("animation.clip.back"));
  source_back_->hide();
  center_row->addWidget(source_back_);
  center_row->addWidget(record_target_); center_row->addWidget(add_layer_);
  right_row->addWidget(fps_preset_); right_row->addWidget(fps_);
  right_row->addWidget(playback_quality_button(right));
  right_row->addWidget(playback_cache_button(editor_, right));
  row->addWidget(left, 0, 0, Qt::AlignVCenter);
  row->addWidget(center, 0, 1, Qt::AlignCenter);
  row->addWidget(right, 0, 2, Qt::AlignRight | Qt::AlignVCenter);
  row->setColumnStretch(0, 1);
  row->setColumnStretch(1, 0);
  row->setColumnStretch(2, 0);
  transport->setFixedHeight(45);
  layout->addWidget(transport);
  transport_bar_ = transport;

  editor_body_ = new QWidget(this);
  editor_body_->setObjectName(QStringLiteral("timelineEditorBody"));
  auto* body_row = body_row_ = new QHBoxLayout(editor_body_);
  body_row->setContentsMargins(0, 0, 0, 0);
  body_row->setSpacing(4);
  // The dope sheet is built inside its final column: moving the finished
  // splitter there would restyle its whole tree.
  auto* dope_body = new QWidget(editor_body_);
#include "timeline_mode_setup.inc"
  keys_->setObjectName(QStringLiteral("timelineKeyArea"));
  keys_->setAccessibleName(QStringLiteral("Dope sheet keys and frame ruler"));
  keys_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  keys_->setSelectionBehavior(QAbstractItemView::SelectItems);
  keys_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  keys_->verticalHeader()->hide();
  keys_->horizontalHeader()->setDefaultSectionSize(28);
  keys_->horizontalHeader()->setMinimumSectionSize(28);
  keys_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  keys_->horizontalHeader()->setSectionsMovable(false);
  keys_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  keys_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  keys_->viewport()->setMouseTracking(true);
  keys_->horizontalHeader()->setMouseTracking(true);
  keys_->setContextMenuPolicy(Qt::ActionsContextMenu);
  playhead_ = new TimelinePlayheadOverlay(keys_, [this](int column) {
    return keys_->frameX(editor_.timeline.active_timeline().playback_start + column);
  });
  playhead_->setGeometry(keys_->rect());
  playhead_handle_ = new TimelinePlayheadHandle(keys_);
  playhead_handle_->setFixedSize(30, 24);
  playhead_->raise();
  playhead_handle_->raise();
  qApp->installEventFilter(this);
  connect(keys_->verticalScrollBar(), &QScrollBar::valueChanged,
          playhead_, qOverload<>(&QWidget::update));
  splitter_->setStretchFactor(0, 0); splitter_->setStretchFactor(1, 1);
  auto* dope_column = new QVBoxLayout(dope_body);
  dope_column->setContentsMargins(0, 0, 0, 0); dope_column->setSpacing(0);
  mouth_bar_ = new MouthChartBar(editor_, *keys_, [this](core::ActionResult result) { command(result); },
                                 [this] { return dopeSheetActive(); }, this, dope_body);
  marker_strip_ = new TimelineMarkerStrip(editor_, *keys_, [this](core::ActionResult result) { command(result); },
                                          [this] { return dopeSheetActive(); }, editor_body_);
  dope_column->addWidget(mouth_bar_); dope_column->addWidget(splitter_, 1);
  body_row->addWidget(dope_body, 1);
  auto& idle = IdlePrebuilder::shared();
  idle.enqueue(this, [this] { ensure_node_graph(); });
  idle.enqueue(this, [this] { ensure_clips(); });
  idle.enqueue(this, [this] { ensure_xsheet(); });
  layout->addWidget(editor_body_, 1);
  editor_body_->hide();

  auto* set_linear = keys_->addAction(QStringLiteral("Linear"));
  auto* set_spline = keys_->addAction(QStringLiteral("Spline"));
  auto* set_step = keys_->addAction(QStringLiteral("Step"));
  setup_timeline_clipboard();
  keys_->addAction(QStringLiteral("Duplicate"), [this] { move_keys(0, true); });
  mirror_keys_action_ = keys_->addAction(ui_icon(u"square-centerline-dashed-horizontal"),
      QStringLiteral("Mirror Selected Keyframes"), [this] { command(editor_.timeline.mirror_selected_keys()); });
  mirror_keys_action_->setObjectName(QStringLiteral("timelineMirrorKeysAction"));
  keys_->addAction(QStringLiteral("Delete"), [this] { delete_keys(); });
  connect(set_linear, &QAction::triggered, this, [this] {
    command(editor_.timeline.set_selected_key_interpolation(core::AnimationInterpolation::linear));
  });
  connect(set_spline, &QAction::triggered, this, [this] {
    command(editor_.timeline.set_selected_key_interpolation(core::AnimationInterpolation::spline));
  });
  connect(set_step, &QAction::triggered, this, [this] {
    command(editor_.timeline.set_selected_key_interpolation(core::AnimationInterpolation::step));
  });

  connect(rewind_, &QPushButton::clicked, this, [this] {
    scrub_to_frame(editor_.timeline.active_timeline().playback_start);
  });
  connect(previous_key_, &QPushButton::clicked, this,
          [this] { frame_command(editor_.timeline.step_to_key(-1)); });
  connect(previous_, &QPushButton::clicked, this,
          [this] { frame_command(editor_.timeline.step_frame(-1)); });
  connect(next_, &QPushButton::clicked, this,
          [this] { frame_command(editor_.timeline.step_frame(1)); });
  connect(next_key_, &QPushButton::clicked, this,
          [this] { frame_command(editor_.timeline.step_to_key(1)); });
  connect(fast_forward_, &QPushButton::clicked, this, [this] {
    scrub_to_frame(editor_.timeline.active_timeline().playback_end);
  });
  connect(play_, &QPushButton::clicked, this, [this] {
    command(editor_.timeline.set_playing(!editor_.timeline.playing()));
    update_timer();
  });
  connect(loop_, &QPushButton::toggled, this, [this](bool on) {
    if (refreshing_) return;
    QSettings().setValue(QStringLiteral("animation/loopPlayback"), on);
    command(editor_.timeline.set_loop_playback(on));
  });
  connect(set_key, &QPushButton::clicked, this, [this] {
    std::vector<std::string> properties;
    if (position_->isChecked()) {
      properties.emplace_back(core::kTransformPositionX);
      properties.emplace_back(core::kTransformPositionY);
    }
    if (rotation_->isChecked()) properties.emplace_back(core::kTransformRotation);
    if (scale_->isChecked()) {
      properties.emplace_back(core::kTransformScaleX);
      properties.emplace_back(core::kTransformScaleY);
    }
    ui::run_field_menu_command(this, this, [this, properties] {
      command(setKeysRequested ? setKeysRequested(properties) : editor_.timeline.add_or_update_keys(properties));
    });
  });
  connect(auto_key_, &QPushButton::toggled, this,
          [this](bool on) { if (!refreshing_) command(editor_.timeline.set_auto_key(on)); });
  // Each click moves the key target on: Base, then every layer the Timeline shows, then Base again.
  connect(record_target_, &QPushButton::clicked, this, [this] {
    const auto layers = editor_.timeline.visible_animation_layers();
    const auto current = editor_.timeline.record_layer();
    std::optional<core::Uuid> next;
    if (!current) {
      if (!layers.empty()) next = layers.front()->id;
    } else {
      const auto found = std::ranges::find_if(layers, [&](const core::AnimationLayer* layer) { return layer->id == *current; });
      if (found != layers.end() && std::next(found) != layers.end()) next = (*std::next(found))->id;
    }
    command(editor_.timeline.set_record_layer(next));
  });
  connect(source_back_, &QPushButton::clicked, this, [this] {
    command(editor_.timeline.edit_animation_source(std::nullopt));
  });
  connect(add_layer_, &QPushButton::clicked, this, [this] {
    const auto& primary = editor_.session.selection().primary;
    if (primary) command(editor_.timeline.add_animation_layer(*primary));
  });
  connect(fps_preset_, &QComboBox::activated, this, [this](int index) {
    custom_fps_ = index == static_cast<int>(kFpsPresets.size());
    fps_->setVisible(custom_fps_);
    if (!custom_fps_) {
      const auto timeline = editor_.timeline.active_timeline();
      command(editor_.timeline.edit_timeline(kFpsPresets[index].value,
          timeline.playback_start, timeline.playback_end));
    }
  });
  connect(fps_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (refreshing_) return;
    const auto& timeline = editor_.timeline.active_timeline();
    custom_fps_ = true;
    displayed_fps_ = fps_->value();
    command(editor_.timeline.edit_timeline(fps_->value(), timeline.playback_start,
                                  timeline.playback_end));
  });
  connect(interpolation_, qOverload<int>(&QComboBox::currentIndexChanged), this,
          [this](int index) {
    if (refreshing_) return;
    command(editor_.timeline.set_default_interpolation(
        index == 0 ? core::AnimationInterpolation::spline :
        index == 1 ? core::AnimationInterpolation::linear :
                     core::AnimationInterpolation::step));
  });
  setup_visibility_ui(dope);
  connect(tracks_, &QTreeWidget::itemSelectionChanged, this,
          [this] { queue_track_selection(); });
  connect(keys_, &QTableView::clicked, this, [this](const QModelIndex& index) {
    select_cell(index.row(), index.column(), QApplication::keyboardModifiers());
  });
  timer_.setSingleShot(true);
  timer_.setTimerType(Qt::PreciseTimer);
  connect(&timer_, &QTimer::timeout, this, [this] {
    ++timer_wakeup_count_;
    const auto expected = static_cast<std::uint64_t>(std::floor(
        playback_clock_.elapsed() * playback_fps_ / 1000.0));
    if (expected <= playback_frames_) {
      update_timer();
      return;
    }
    const auto due = static_cast<std::uint32_t>(std::min<std::uint64_t>(
        expected - playback_frames_, std::numeric_limits<std::uint32_t>::max()));
    playback_frames_ = expected;
    const auto playing = editor_.evaluation.continuous_input();  // through the refresh below
    const auto before = editor_.timeline.current_frame();
    const auto result = editor_.timeline.advance_playback(due);
    if (!result.ok) timer_.stop();
    else if (editor_.timeline.playing() && editor_.timeline.current_frame() == before) {
      // Held while the simulation catches up (or a gesture pins the frame).
      // Restart the clock so the wait is not replayed as a skipped backlog.
      playback_clock_.start();
      playback_frames_ = 0;
    }
    if (result.ok && playback_frame_changed_) playback_frame_changed_();
    if (!result.ok && error_) error_(QString::fromStdString(result.message));
    refresh_playback_frame();
  });
  new TimelineHotkeys(*this);
  refresh();
}

bool TimelinePanel::ownsEditorWidget(const QWidget* widget) const {
  return widget && (widget == this || isAncestorOf(widget) || (editor_docks_ && editor_docks_->owns(widget)));
}

bool TimelinePanel::dopeSheetActive() const {
  return mode_->currentIndex() == 0 || (editor_docks_ && editor_docks_->detached(0));
}

FCurveEditor* TimelinePanel::curveEditor() const { return curves_; }

NodeGraphPanel* TimelinePanel::graphEditor() { ensure_node_graph(); return node_graph_; }

void TimelinePanel::ensure_node_graph() {
  if (node_graph_) return;
  node_graph_ = new NodeGraphPanel(editor_, changed_, error_, editor_body_);
  node_graph_->hide();
  body_row_->addWidget(node_graph_, 1);
  if (graphEditorCreated) graphEditorCreated(*node_graph_);
}

void TimelinePanel::ensure_clips() {
  if (clips_) return;
  clips_ = new ClipsPanel(editor_, changed_, [this] {
    if (valuePreviewed) valuePreviewed();
    else playback_command({true, {}});
  }, error_, editor_body_);
  clips_->hide();
  // A clip's source opens in the Dope Sheet, where its keys are edited.
  clips_->setSourceOpened([this] { mode_->setCurrentIndex(0); });
  body_row_->addWidget(clips_, 1);
}

void TimelinePanel::ensure_storyboard() {
  if (storyboard_) return;
  storyboard_ = new StoryboardView(editor_, changed_, error_, editor_body_);
  storyboard_->frameArtboard = [this](const core::Uuid& id) { if (frameArtboard) frameArtboard(id); };
  // Read at click time: a restored Storyboard is created before the desktop sets it.
  storyboard_->revealArtboard = [this](const core::Uuid& id) {
    if (revealArtboard) {
      revealArtboard(id);
      return;
    }
    if (editor_.artboards.activate_artboard(id).ok && frameArtboard) frameArtboard(id);
  };
  storyboard_->hide();
  body_row_->addWidget(storyboard_, 1);
}

void TimelinePanel::ensure_xsheet() {
  if (xsheet_) return;
  xsheet_ = new XsheetView(editor_, {[this](core::ActionResult result) { command(result); },
      [this](QMenu& menu) { drawing_lane_->populate_menu(menu); }, [this](std::int32_t delta) { move_keys(delta, false); },
      [this](const std::vector<core::Uuid>& targets, QColor color) { apply_label_color(targets, color); }}, editor_body_);
  xsheet_->hide();
  body_row_->addWidget(xsheet_, 1);
}

void TimelinePanel::setNodeGraph(core::NodeGraphRef ref, bool open) {
  graphEditor()->setGraph(std::move(ref));
  if (open) { mode_->setCurrentIndex(2); setExpanded(true); node_graph_->focusCanvas(); }
}

void TimelinePanel::setExpanded(bool expanded) {
  if (!expanded) cancel_key_drag();
  editor_body_->setVisible(expanded);
  mode_rail_->setVisible(expanded && !node_graph_only_);
  setMinimumHeight(expanded ? 180 : 0);
}

void TimelinePanel::setNodeGraphOnly(bool only) {
  if (only && mode_->currentIndex() != 2) mode_->setCurrentIndex(2);
  if (node_graph_only_ == only) return;
  node_graph_only_ = only;
  if (only) cancel_key_drag();
  overview_->setVisible(!only);
  transport_bar_->setVisible(!only);
  mode_rail_->setVisible(!only && !editor_body_->isHidden());
}

bool TimelinePanel::nodeGraphActive() const { return mode_->currentIndex() == 2; }

void TimelinePanel::dockModeRail(QWidget* dock, int x, int top) {
  if (mode_rail_->parentWidget() != dock) mode_rail_->setParent(dock);
  mode_rail_->setGeometry(x, top + overview_->height() + 45, 34, mode_rail_->sizeHint().height());
  mode_rail_->setVisible(!node_graph_only_ && !editor_body_->isHidden());
}

std::uint64_t TimelinePanel::structural_rebuild_count() const noexcept {
return structural_rebuild_count_;
}

std::uint64_t TimelinePanel::timer_wakeup_count() const noexcept {
return timer_wakeup_count_;
}

void TimelinePanel::refresh(QJsonObject* section_timings, bool position_tangent_preview) {
  QElapsedTimer section_timer;
  if (section_timings) section_timer.start();
  const auto section = [&](const char* name) {
    if (!section_timings) return;
    section_timings->insert(QString::fromLatin1(name), section_timer.nsecsElapsed() / 1e6);
    section_timer.restart();
  };
  refreshing_ = true;
  const bool can_mirror = !editor_.session.transaction_active() &&
      editor_.timeline.timeline_selection().keys.size() + editor_.timeline.timeline_selection().exposures.size() > 1;
  mirror_keys_action_->setEnabled(can_mirror);
  const bool retain_tangent_model = position_tangent_preview &&
      mode_->currentIndex() == 1 && !(editor_docks_ && editor_docks_->detached(0)) && !track_model_changed(true);
  overview_->refresh(retain_tangent_model);
  if (!retain_tangent_model) range_->refresh();
  section("transport_overview_range");
  // Tangent dragging occurs in graph mode. Retain unchanged transport controls
  // and track rows, but always reload the edited curves. Dope-sheet markers can
  // depend on interpolation/tangents, so that mode retains the complete route.
  if (retain_tangent_model) {
    curves_->refresh(true);
    section("transport_curves");
    refreshing_ = false;
    return;
  }
  const auto& timeline = editor_.timeline.active_timeline();
  const auto board = editor_.session.active_artboard_id();
  if (board != fps_board_ || timeline.fps != displayed_fps_) custom_fps_ = false;
  fps_board_ = board; displayed_fps_ = timeline.fps;
  const int preset = fps_preset_index(timeline.fps);
  fps_preset_->setCurrentIndex(custom_fps_ ? static_cast<int>(kFpsPresets.size()) : preset);
  fps_->setVisible(custom_fps_ || preset == static_cast<int>(kFpsPresets.size()));
  fps_->setValue(timeline.fps);
  set_icon_button(play_, editor_.timeline.playing() ? u"pause" : u"play",
                  editor_.timeline.playing() ? QStringLiteral("Pause animation")
                                    : QStringLiteral("Play animation. Hold its hotkey (Space) to preview: on release "
                                                     "the playhead returns to where playback started."));
  loop_->setChecked(editor_.timeline.loop_playback());
  auto_key_->setChecked(editor_.timeline.auto_key());
  auto_key_->setText(QStringLiteral("● Auto Key"));
  if (!auto_key_->property("autoKeyActive").isValid() ||
      auto_key_->property("autoKeyActive").toBool() != editor_.timeline.auto_key()) {
    auto_key_->setProperty("autoKeyActive", editor_.timeline.auto_key());
    auto_key_->style()->unpolish(auto_key_);
    auto_key_->style()->polish(auto_key_);
  }
  interpolation_->setCurrentIndex(
      editor_.timeline.default_interpolation() == core::AnimationInterpolation::spline ? 0 :
      editor_.timeline.default_interpolation() == core::AnimationInterpolation::linear ? 1 : 2);
  filter_->setCurrentIndex(editor_.timeline.timeline_filter() == core::TimelineFilter::selection ? 0 : 1);
  content_filter_->setCurrentIndex(animated_only_ ? 1 : 0);
  refresh_layer_controls();
  mouth_bar_->refresh(); marker_strip_->refresh();
  if (mode_->currentIndex() == 3) ensure_clips();
  if (mode_->currentIndex() == 4) ensure_xsheet();
  if (mode_->currentIndex() == 5) ensure_storyboard();
  if (mode_->currentIndex() == 2) ensure_node_graph();
  if (clips_ && clips_->isVisible()) clips_->refresh();
  if (storyboard_ && storyboard_->isVisible()) storyboard_->refresh();
  if (xsheet_ && xsheet_->isVisible()) xsheet_->refresh();
  if (node_graph_ && node_graph_->isVisible()) node_graph_->refresh();
  if (mode_->currentIndex() >= 2 && !dopeSheetActive() && !(editor_docks_ && editor_docks_->detached(1))) {
    refreshing_ = false; update_timer(); return;
  }
  std::optional<TrackModelContent> content; const bool model_changed = track_model_changed(false, &content);
  const bool selection_changed = track_model_timeline_selection_ != editor_.timeline.timeline_selection();
  section("transport_controls_model_check");
  if (model_changed && !(content && update_key_rows(std::move(*content)))) rebuild_tracks(section_timings);
  else if (selection_changed && !track_selection_mouse_down_ && !track_selection_pending_)
    refresh_track_selection();
  section("transport_rebuild_tracks");
  curves_->refresh(model_changed || selection_changed);
  section("transport_curves");
  refresh_playhead(timeline);
  refreshing_ = false;
  update_timer();
  section("transport_playhead_timer");
}

bool TimelinePanel::marker_key(const QKeyEvent& event) {
  if (hotkeys().matches(QStringLiteral("timelineAddMarker"), event)) {
    if (!event.isAutoRepeat()) marker_strip_->add_at_playhead();
    return true;
  }
  for (const auto& [id, direction] : {std::pair{QStringLiteral("timelinePreviousMarker"), -1}, std::pair{QStringLiteral("timelineNextMarker"), 1}})
    if (hotkeys().matches(id, event)) { frame_command(editor_.timeline.step_to_marker(direction)); return true; }
  return false;
}

bool TimelinePanel::playbackKey(QKeyEvent* event) {
  // A press shorter than this is a tap and keeps playing after release.
  constexpr qint64 hold_ms = 250;
  if (event->type() == QEvent::KeyRelease) {
    if (!playback_hold_key_ || event->key() != playback_hold_key_) return false;
    event->accept();
    if (event->isAutoRepeat()) return true;
    playback_hold_key_ = 0;
    if (playback_hold_clock_.elapsed() < hold_ms) return true;
    if (editor_.timeline.playing()) {
      command(editor_.timeline.set_playing(false));
      update_timer();
    }
    scrub_to_frame(playback_hold_start_frame_);
    return true;
  }
  if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) return false;
  // As the button hotkey did: only while the transport is shown and usable.
  if (!play_->isVisible() || !play_->isEnabled()) return false;
  struct Binding {
    const char* id;
    std::int32_t direction;
    bool to_key;
  };
  constexpr Binding bindings[] = {
      {"timelinePlay", 1, false},
      {"timelinePlayReverse", -1, false},
      {"timelinePlayToNextKey", 1, true},
      {"timelinePlayToPreviousKey", -1, true},
  };
  for (const auto& binding : bindings) {
    if (!hotkeys().matches(QString::fromLatin1(binding.id), *event)) continue;
    event->accept();
    if (event->type() == QEvent::ShortcutOverride || event->isAutoRepeat()) return true;
    playback_hold_key_ = 0;
    if (binding.to_key) {
      const auto& range = editor_.timeline.active_timeline();
      const auto key = editor_.timeline.key_frame(binding.direction);
      const auto stop = key.value_or(binding.direction > 0 ? range.playback_end : range.playback_start);
      if (stop != editor_.timeline.current_frame()) command(editor_.timeline.play(binding.direction, stop));
      update_timer();
      return true;
    }
    if (editor_.timeline.playing()) {
      command(editor_.timeline.set_playing(false));
      update_timer();
      return true;
    }
    const auto start = editor_.timeline.current_frame();
    command(binding.direction > 0 ? editor_.timeline.set_playing(true) : editor_.timeline.play(-1));
    update_timer();
    if (editor_.timeline.playing()) {
      playback_hold_key_ = event->key();
      playback_hold_start_frame_ = start;
      playback_hold_clock_.start();
    }
    return true;
  }
  return false;
}

void TimelinePanel::keyPressEvent(QKeyEvent* event) {
  const int mode = editor_docks_ ? editor_docks_->focusedEditor() : mode_->currentIndex();
  if (hotkeys().matches(QStringLiteral("timelinePlay"), *event)) {
    command(editor_.timeline.set_playing(!editor_.timeline.playing())); update_timer(); return;
  }
  if (marker_key(*event)) return;
  if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
    if (mode == 3) { command(editor_.hierarchy.delete_selection()); return; }
    if (mode == 2) { graphEditor()->deleteNodes(); return; }
    delete_keys(); return;
  }
  if ((event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) && event->modifiers() == Qt::ControlModifier) {
    frame_command(editor_.drawing_layers.step_to_drawing(event->key() == Qt::Key_Left ? -1 : 1)); return;
  }
  if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
    const auto direction = event->key() == Qt::Key_Left ? -1 : 1;
    if (mode < 2 && (!editor_.timeline.timeline_selection().keys.empty() ||
                                      !editor_.timeline.timeline_selection().exposures.empty()))
      move_keys(direction, event->modifiers().testFlag(Qt::AltModifier));
    else frame_command(editor_.timeline.step_frame(direction));
    return;
  }
  QWidget::keyPressEvent(event);
}

// `,` / `.` drawing navigation for the whole window, whichever panel has focus
// (canvas, Object Manager, timeline), except while typing text.
bool TimelinePanel::drawing_flip_event(QObject* watched, QEvent* event) {
  if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease) return false;
  const auto* key = static_cast<QKeyEvent*>(event);
  auto* focus = QApplication::focusWidget();
  if (!DrawingFlip::flip_key(key) || !(watched == focus || (!focus && watched == window())) ||
      (static_cast<QWidget*>(watched)->window() != window() && !ownsEditorWidget(focus)) || DrawingFlip::typing(focus) || editor_.session.text_edit() ||
      (editor_.drawing_layers.selected_drawing_layers().empty() && !ownsEditorWidget(focus))) return false;
  const auto selection = editor_.session.selection_intent_generation();
  const auto result = event->type() == QEvent::KeyPress ? drawing_flip_.press(editor_, key)
                                                        : drawing_flip_.release(editor_, key);
  if (!result) return false;
  // The selection follows the exposed cel: refresh selection-dependent panels too.
  if (editor_.session.selection_intent_generation() != selection && result->ok) command(*result);
  else frame_command(*result);
  return true;
}

QPushButton* TimelinePanel::button(QString text, QString accessible, QWidget* parent) {
  auto* result = new QPushButton(std::move(text), parent);
  result->setAccessibleName(std::move(accessible));
  result->setMinimumHeight(34);
  return result;
}

QPushButton* TimelinePanel::icon_button(QStringView icon, QString accessible,
                                QWidget* parent) {
  auto* result = button({}, accessible, parent);
  result->setFixedWidth(34);
  set_icon_button(result, icon, std::move(accessible), {19, 19});
  return result;
}

QCheckBox* TimelinePanel::group_checkbox(QString text, QString group,
                                  SegmentedCheckBox::Edge edge, QWidget* parent) {
  auto* result = new SegmentedCheckBox(std::move(text), edge, parent);
  result->setObjectName(QStringLiteral("timeline") + group);
  result->setAccessibleName(QStringLiteral("Include ") + group);
  result->setToolTip(QStringLiteral("Include ") + group + QStringLiteral(" when setting keys"));
  result->setChecked(true);
  result->setFixedSize(34, 34);
  return result;
}

void TimelinePanel::command(const core::ActionResult& result) {
  if (result.ok && editor_.session.transaction_active() && playback_frame_changed_ &&
      (!curves_ || !curves_->canvas()->streamingPositionTangents())) {
    playback_command(result);
    return;
  }
  if (!result.ok && error_) error_(QString::fromStdString(result.message));
  if (result.ok && changed_) {
    changed_();
    return;
  }
  refresh();
}

void TimelinePanel::playback_command(const core::ActionResult& result) {
  if (!result.ok && error_) error_(QString::fromStdString(result.message));
  if (result.ok && playback_frame_changed_) playback_frame_changed_();
  refresh();
}

void TimelinePanel::finish_scrub() {
  if (std::exchange(interactive_scrub_, false)) frame_command(editor_.timeline.finish_frame_scrub());
}

void TimelinePanel::scrub_to_frame(std::int32_t frame, bool interactive) {
  if (frame == editor_.timeline.current_frame()) return;
  // An interactive scrub is continuous input through the refresh it causes: nothing waits for its
  // evaluation, and the canvas shows the frame once the evaluation thread publishes it.
  std::optional<core::EvaluationSession::ContinuousInput> scrubbing;
  if (interactive) scrubbing.emplace(editor_.evaluation.continuous_input());
  const auto generation = editor_.frame.scene().generation;
  const bool unanimated = editor_.session.document().container_animation_tracks().empty();
  const auto warning = editor_.evaluation.evaluation_warning();
  interactive_scrub_ |= interactive;
  const auto result = editor_.timeline.set_current_frame(frame, interactive);
  const auto& current_warning = editor_.evaluation.evaluation_warning();
  const bool warning_changed = warning.has_value() != current_warning.has_value() ||
      (warning && (warning->owner != current_warning->owner ||
                   warning->detail != current_warning->detail ||
                   warning->stale_cache != current_warning->stale_cache));
  // Preserve the playhead-only route when nothing sampled or diagnosed changed.
  if (result.ok && unanimated && playback_frame_changed_ &&
      generation == editor_.frame.scene().generation && !warning_changed)
    playback_command(result);
  else frame_command(result);
}

void TimelinePanel::frame_command(const core::ActionResult& result) {
  if (!result.ok) { if (error_) error_(QString::fromStdString(result.message)); refresh(); }
  else if (frameScrubbed) frameScrubbed();
  else command(result);
}

// A played frame changes the playhead and the cache coverage, nothing else in the transport. A full
// refresh repaints controls whose content did not change (the range fields, the play button), and
// every repaint commits the window: the compositor then shows canvas frames unevenly.
void TimelinePanel::refresh_playback_frame() {
  const auto revision = editor_.session.document().mutation_revision();
  const int mode = mode_->currentIndex();
  if (!editor_.timeline.playing() || playback_refresh_revision_ != revision || playback_refresh_mode_ != mode) {
    refresh();
    playback_refresh_revision_ = revision;
    playback_refresh_mode_ = mode;
    return;
  }
  refreshing_ = true;
  overview_->refresh(false);
  if (clips_ && clips_->isVisible()) clips_->refresh();
  if (xsheet_ && xsheet_->isVisible()) xsheet_->refresh();
  if (node_graph_ && node_graph_->isVisible()) node_graph_->refresh();
  if (mode < 2 || dopeSheetActive() || (editor_docks_ && editor_docks_->detached(1))) {
    curves_->refresh(false);
    refresh_playhead(editor_.timeline.active_timeline());
  }
  refreshing_ = false;
  update_timer();
}

void TimelinePanel::update_timer() {
  if (!editor_.timeline.playing()) {
    timer_.stop();
    playback_clock_.invalidate();
    playback_frames_ = 0;
    playback_fps_ = 0.0;
    return;
  }
  const double fps = editor_.timeline.active_timeline().fps;
  if (!playback_clock_.isValid() || playback_fps_ != fps) {
    playback_clock_.start();
    playback_frames_ = 0;
    playback_fps_ = fps;
  }
  const double next_deadline_ms =
      static_cast<double>(playback_frames_ + 1) * 1000.0 / playback_fps_;
  const auto remaining_ms = static_cast<int>(std::ceil(
      next_deadline_ms - static_cast<double>(playback_clock_.elapsed())));
  timer_.start(std::max(1, remaining_ms));
}

void TimelinePanel::refresh_playhead(const core::TimelineIntent& timeline) {
  // In Edit Source the key area shows the clip's own frames, so the playhead does too.
  playhead_column_ = editor_.timeline.current_edit_frame() - timeline.playback_start;
  playhead_->setColumn(playhead_column_);
  playhead_handle_->setFrame(editor_.timeline.current_edit_frame());
  position_playhead();
}

void TimelinePanel::position_playhead() {
  playhead_->refreshLine();
  const QRect viewport = keys_->viewport()->geometry();
  if (playhead_column_ < 0 || playhead_column_ >= keys_->columnCount()) {
    playhead_handle_->hide();
    return;
  }
  const int x = viewport.left() + int(std::round(keys_->frameX(editor_.timeline.current_edit_frame())));
  if (x < viewport.left() - playhead_handle_->width() / 2 ||
      x > viewport.right() + playhead_handle_->width() / 2) {
    playhead_handle_->hide();
    return;
  }
  playhead_handle_->move(std::clamp(x - playhead_handle_->width() / 2, viewport.left(),
      std::max(viewport.left(), viewport.right() - playhead_handle_->width() + 1)),
      std::max(1, keys_->horizontalHeader()->geometry().bottom() - playhead_handle_->height() + 1));
  playhead_handle_->show();
  playhead_->raise();
  playhead_handle_->raise();
}

void TimelinePanel::scrub_at(QObject* surface, QPoint position) {
  int column = -1;
  if (surface == keys_->horizontalHeader() || surface == keys_->viewport())
    column = keys_->columnAt(position.x());
  if (column < 0 || column >= keys_->columnCount()) return;
  const auto frame = editor_.timeline.active_timeline().playback_start + column;
  scrub_to_frame(editor_.timeline.scene_frame_for_edit(frame), true);
}

std::vector<core::TrackKeyRef> TimelinePanel::cell_keys(const QModelIndex& cell) const {
  std::vector<core::TrackKeyRef> refs;
  if (const auto* key = keys_->keyCell(cell.row(), cell.column()))
    for (const auto& id : key->keys) refs.push_back({keys_->keyModel().track(cell.row()), id});
  return refs;
}

void TimelinePanel::select_cell(int row, int column, Qt::KeyboardModifiers modifiers) {
  const auto cell = keys_->keyIndex(row, column);
  if (!cell.isValid()) { scrub_to_frame(editor_.timeline.scene_frame_for_edit(
      editor_.timeline.active_timeline().playback_start + column)); return; }
  const auto refs = cell_keys(cell); if (refs.empty()) return;
  const auto ref = refs.front();
  if (modifiers.testFlag(Qt::ShiftModifier) && editor_.timeline.timeline_selection().primary_key &&
      editor_.timeline.timeline_selection().primary_key->track == ref.track) {
    const auto* track = editor_.session.document().find_container_animation_track(ref.track);
    const auto a = std::ranges::find(track->keys, editor_.timeline.timeline_selection().primary_key->key,
                                     &core::AnimationKey::id);
    const auto b = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
    std::vector<core::TrackKeyRef> range;
    if (a != track->keys.end() && b != track->keys.end())
      for (auto i = std::min(a, b); i <= std::max(a, b); ++i) range.push_back({track->id, i->id});
    for (const auto& key : range) (void)editor_.timeline.select_timeline_key(key, core::SelectionGesture::add);
    for (const auto& key : refs) (void)editor_.timeline.select_timeline_key(key, core::SelectionGesture::add);
    command({true, {}});
    return;
  }
  const bool all = std::ranges::all_of(refs, [&](const auto& key) {
    return std::ranges::find(editor_.timeline.timeline_selection().keys, key) != editor_.timeline.timeline_selection().keys.end();
  });
  core::ActionResult result{true, {}};
  for (std::size_t i = 0; i < refs.size(); ++i) {
    result = editor_.timeline.select_timeline_key(refs[i], modifiers.testFlag(Qt::ControlModifier)
        ? (all ? core::SelectionGesture::toggle : core::SelectionGesture::add)
        : (i || modifiers.testFlag(Qt::ShiftModifier) ? core::SelectionGesture::add : core::SelectionGesture::replace));
    if (!result.ok) break;
  }
  command(result);
}

void TimelinePanel::move_keys(std::int32_t delta, bool duplicate) {
  command(editor_.timeline.move_selected_keys(delta, duplicate));
}

void TimelinePanel::delete_keys() { command(editor_.timeline.delete_selected_keys()); }

void TimelinePanel::setup_timeline_clipboard() {
  tracks_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tracks_, &QTreeWidget::customContextMenuRequested, this, &TimelinePanel::show_timeline_track_menu);
  keys_->addAction(QStringLiteral("Copy Keys"), [this] { command(editor_.timeline.copy_timeline_animation(true)); });
  keys_->addAction(QStringLiteral("Paste Animation at Playhead"), [this] { command(editor_.timeline.paste_timeline_animation()); });
}

void TimelinePanel::show_timeline_track_menu(QPoint point) {
  auto* item = tracks_->itemAt(point);
  if (!item) return;
  const core::Uuid id{item->data(0, Qt::UserRole).toString().toStdString()};
  const core::Uuid owner{item->data(0, Qt::UserRole+1).toString().toStdString()};
  if (!editor_.session.document().find_container_animation_track(id) && !editor_.session.document().contains_node(owner)) return;
  if (!item->isSelected()) {
    tracks_->clearSelection();
    tracks_->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
  }
  commit_track_selection();
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("timelineTrackContextMenu"));
  auto* copy = menu.addAction(QStringLiteral("Copy Tracks"), [this] { command(editor_.timeline.copy_timeline_animation(false)); });
  copy->setEnabled(!editor_.timeline.timeline_selection().tracks.empty());
  menu.addAction(QStringLiteral("Paste Animation"), [this] { command(editor_.timeline.paste_timeline_animation()); });
  menu.addSeparator();
  if (const auto* track = editor_.session.document().find_container_animation_track(id)) {
    const bool enabled = track->enabled;
    menu.addAction(enabled ? QStringLiteral("Disable Track") : QStringLiteral("Enable Track"),
        [this, id, enabled] { command(editor_.timeline.set_animation_track_enabled(id, !enabled)); });
    const auto selected = editor_.timeline.timeline_selection().tracks;
    menu.addAction(selected.size() > 1 ? QStringLiteral("Delete Tracks") : QStringLiteral("Delete Track"),
        [this, selected] { command(editor_.timeline.delete_animation_tracks(selected)); });
  } else {
    if (editor_.drawing_layers.selected_drawing_layers().empty() && editor_.session.document().find_group(owner) &&
        editor_.session.document().find_group(owner)->drawing_sheet) command(editor_.session.set_selection(owner));
    drawing_lane_->populate_menu(menu);
    menu.addAction(QStringLiteral("Object Label Color"), [this, owner] {
      for (QTreeWidgetItemIterator it(tracks_); *it; ++it)
        if ((*it)->data(0, Qt::UserRole+1).toString().toStdString() == owner.text()) {
          show_timeline_colors(*it); break;
        }
    });
  }
  menu.exec(tracks_->viewport()->mapToGlobal(point));
}

bool TimelinePanel::timeline_clipboard_event(QObject* watched, QEvent* event) {
  const bool tree = watched == tracks_ || watched == tracks_->viewport();
  if (!tree && watched != keys_ && watched != keys_->viewport()) return false;
  if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
  const auto* key = static_cast<QKeyEvent*>(event);
  const bool copy = key->matches(QKeySequence::Copy), paste = key->matches(QKeySequence::Paste);
  if (!copy && !paste) return false;
  event->accept();
  if (event->type() == QEvent::KeyPress) {
    if (tree && track_selection_pending_) commit_track_selection();
    command(copy ? editor_.timeline.copy_timeline_animation(!tree) : editor_.timeline.paste_timeline_animation());
  }
  return true;
}

QRect TimelinePanel::timeline_swatch_rect(QTreeWidgetItem* item) const {
  if (!item || item->icon(0).isNull()) return {};
  return static_cast<TimelineTrackDelegate*>(tracks_->itemDelegate())->decorationRect(
      tracks_->indexFromItem(item), tracks_->visualItemRect(item));
}

void TimelinePanel::apply_label_color(const std::vector<core::Uuid>& targets, QColor color) {
  for (QTreeWidgetItemIterator it(tracks_); *it; ++it) {
    const core::Uuid id{(*it)->data(0, Qt::UserRole+1).toString().toStdString()};
    if (std::ranges::find(targets, id) == targets.end()) continue;
    QPixmap swatch(10, 10); swatch.fill(color); (*it)->setIcon(0, QIcon(swatch));
  }
  keys_->refreshObjectColors();
}

void TimelinePanel::show_timeline_colors(QTreeWidgetItem* item) {
  if (!item || item->data(0, Qt::UserRole+1).toString().isEmpty()) return;
  const core::Uuid owner{item->data(0, Qt::UserRole+1).toString().toStdString()};
  const QPoint anchor = tracks_->viewport()->mapToGlobal(timeline_swatch_rect(item).bottomLeft());
  if (track_selection_pending_) commit_track_selection();
  auto targets = editor_.session.selection().ordered;
  if (std::ranges::find(targets, owner) == targets.end()) targets = {owner};
  auto* menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("timelineColorPalette"));
  menu->setAccessibleName(QStringLiteral("Object label colors"));
  menu->setAttribute(Qt::WA_DeleteOnClose);
  add_label_color_swatches(*menu, targets, [this, targets](QColor color) { apply_label_color(targets, color); });
  menu->popup(anchor);
  menu->findChild<QPushButton*>()->setFocus(Qt::PopupFocusReason);
}

bool TimelinePanel::timeline_color_event(QObject* watched, QEvent* event) {
  if (watched != tracks_->viewport() || event->type() != QEvent::MouseButtonPress) return false;
  const auto* mouse = static_cast<QMouseEvent*>(event);
  if (mouse->button() != Qt::LeftButton) return false;
  auto* item = tracks_->itemAt(mouse->position().toPoint());
  // Only object rows own a label color; linked swatch rows show a chain marker.
  if (!item || item->data(0, Qt::UserRole+1).toString().isEmpty()) return false;
  if (!timeline_swatch_rect(item).contains(mouse->position().toPoint())) return false;
  show_timeline_colors(item); return true;
}

}  // namespace vecto::ui::windows
