#include "desktop_harness_window.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto_desktop {

void DesktopHarnessWindow::run_motion_path_stress(const QString& output) {
  using namespace vecto::core;
  smoke_ = true;
  canvas_->enable_motion_path_diagnostics();
  bool passed = true;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { passed = false; std::fprintf(stderr, "Motion path stress: %s\n", message); }
    return ok;
  };
  const auto wait = [](int ms) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < ms) { QApplication::processEvents(); QThread::msleep(1); }
  };
  const auto memory = motion_path_private_bytes;
  int edit_batches = 6;
  const auto arguments = QApplication::arguments();
  const int batches_argument = arguments.indexOf("--motion-path-stress-batches");
  if (batches_argument >= 0) {
    bool valid = false;
    if (batches_argument + 1 < arguments.size())
      edit_batches = arguments[batches_argument + 1].toInt(&valid);
    if (!check(valid && edit_batches >= 1 && edit_batches <= 100,
        "--motion-path-stress-batches requires an integer from 1 to 100")) {
      QApplication::exit(1); return;
    }
  }
  const auto renderer_snapshot = [&] {
    const auto metrics = canvas_->metrics();
    const auto resources = canvas_->renderer_resources(true);
    return QJsonObject{
        {"adapter_id", QString::number(metrics.adapter_luid, 16)},
        {"device_id", QString::number(metrics.device_luid, 16)},
        {"generation", static_cast<double>(metrics.generation)},
        {"resize_commits", static_cast<double>(metrics.resize_commits)},
        {"active_generations", static_cast<int>(metrics.active_generations)},
        {"swap_chain_buffers", static_cast<int>(metrics.swap_chain_buffer_count)},
        {"effect_surface_allocations", static_cast<double>(metrics.effect_surface_allocations)},
        {"path_resources_created", static_cast<double>(metrics.skia_path_resources_created)},
        {"path_resources_updated", static_cast<double>(metrics.skia_path_resources_updated)},
        {"interactive_readbacks", static_cast<double>(metrics.interactive_readbacks)},
        {"explicit_sample_readbacks", static_cast<double>(metrics.explicit_sample_readbacks)},
        {"retained_cache_bytes", static_cast<double>(metrics.retained_cache_bytes)},
        {"skia_resources", resources.skia_resources},
        {"skia_cache_bytes", static_cast<double>(resources.skia_cache_bytes)},
        {"skia_cache_limit", static_cast<double>(resources.skia_cache_limit)},
        {"app_texture_bytes", static_cast<double>(resources.app_texture_bytes)},
        {"skia_purgeable_bytes", static_cast<double>(resources.skia_purgeable_bytes)},
        {"video_memory_available", resources.video_memory_available},
        {"video_memory_shared", resources.video_memory_shared},
        {"local_video_bytes", static_cast<double>(resources.local_video_bytes)},
        {"local_video_budget", static_cast<double>(resources.local_video_budget)}};
  };
  const auto widget_snapshot = [&] {
    const double private_bytes = memory();
    const auto cache = PlaybackCache::instance().metrics();
    const QJsonObject playback_cache{
        {"ram_bytes", static_cast<double>(cache.ram)}, {"gpu_bytes", static_cast<double>(cache.gpu)},
        {"ram_limit", static_cast<double>(cache.ram_limit)}, {"gpu_limit", static_cast<double>(cache.gpu_limit)},
        {"scratch_bytes", static_cast<double>(cache.scratch)}, {"peak_scratch_bytes", static_cast<double>(cache.peak_scratch)},
        {"hits", static_cast<double>(cache.hits)}, {"misses", static_cast<double>(cache.misses)},
        {"evictions", static_cast<double>(cache.evictions)}, {"rejected", static_cast<double>(cache.rejected)},
        {"readbacks", static_cast<double>(cache.readbacks)}, {"workers", static_cast<int>(cache.workers)},
        {"peak_workers", static_cast<int>(cache.peak_workers)}, {"worker_limit", static_cast<int>(cache.worker_limit)}};
    QJsonObject classes;
    const auto widgets = QApplication::allWidgets();
    for (const auto* widget : widgets) {
      const QString name = widget->metaObject()->className();
      classes.insert(name, classes.value(name).toInt() + 1);
    }
    return QJsonObject{{"private_bytes", private_bytes}, {"widgets", widgets.size()},
        {"process_resources", motion_path_process_resources()}, {"renderer", renderer_snapshot()},
        {"playback_cache", playback_cache},
        {"widget_classes", classes},
#ifdef _WIN32
        {"gdi_objects", static_cast<int>(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS))},
        {"user_objects", static_cast<int>(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS))},
#endif
        {"platform", motion_path_platform_metadata(*this)}};
  };
  check(QDir().mkpath(output), "evidence directory");
  Document document = Document::make_new();
  check(document.set_artboard_timeline(document.artboard().id, 24, 0, 10000), "fixture timeline");
  const auto parent = document.create_group({document.artboard().id, {}, 0});
  std::vector<Uuid> owners;
  for (int i = 0; i < 6; ++i) {
    const auto owner = document.create_rectangle({document.artboard().id, parent, static_cast<std::size_t>(i)},
        TransformIntent{Point{300.0, 180.0 + i * 110.0}});
    owners.push_back(owner);
    const int step = i % 2 ? 100 : 2500;
    for (int frame = 0; frame <= 10000; frame += step) {
      const auto key = document.upsert_animation_key(owner, std::string(kTransformPositionX),
          frame, 300.0 + 1000.0 * (0.5 + 0.5 * std::sin(frame * 0.001 + i)),
          AnimationInterpolation::spline);
      check(key.has_value(), "fixture position key");
    }
  }
  const auto* procedural_track = document.find_base_animation_track(owners.front(), kTransformPositionX);
  AnimationProcedure profile;
  profile.family = MotionFamily::bounce; profile.direction = MotionDirection::out;
  check(procedural_track && document.set_animation_procedures(
      {{procedural_track->id, procedural_track->keys.front().id}}, profile), "fixture procedural interval");
  for (const int frame : {0, 5000, 10000})
    check(document.upsert_animation_key(parent, std::string(kTransformPositionY), frame,
        frame == 5000 ? 60.0 : 0.0, AnimationInterpolation::spline).has_value(), "parent key");
  // A static, unrelated branch makes its presence reproducible in evaluator counts.
  for (int i = 0; i < 24; ++i) (void)document.create_rectangle(Point{1600.0, 40.0 + i * 40.0});
  const auto fixture = std::filesystem::path((output + "/stress.vecto").toStdU16String());
  if (!check(DocumentCodec::write_atomic(fixture, document).ok && editor_.session.open(fixture).ok,
      "save and open fixed stress document")) { QApplication::exit(1); return; }
  const auto source = DocumentCodec::encode(editor_.session.document());
  resize(1920, 1080); apply_layout(); raise(); activateWindow();
#ifdef _WIN32
  SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
      SWP_NOMOVE | SWP_NOSIZE);
#endif
  check(editor_.session.set_selection(owners, owners.front()).ok, "multi-selection");
#include "motion_path_range_desktop_evidence.inc"
#include "motion_path_gallery_desktop_evidence.inc"
#include "motion_path_handle_desktop_evidence.inc"
  check(editor_.motion.set_motion_path_range(MotionPathRange{0, 10000}).ok, "long selected range");
  const auto submission_before = canvas_->motion_path_request_metrics();
  QElapsedTimer latency; latency.start();
  sync_panels(); canvas_->fit_canvas();
  const double submission_ms = latency.nsecsElapsed() / 1e6;
  const auto submission_paths = canvas_->motion_path_request_metrics();
  double first_paths_ms = -1;
  const auto& job = canvas_->motion_path_diagnostic_job();
  if(job.paths().size()==owners.size() && std::ranges::all_of(job.paths(),[](const auto& path){return bool(path);}))
    first_paths_ms=submission_ms;
  while (job.busy() && latency.elapsed() < 60000) {
    QApplication::processEvents();
    if (first_paths_ms < 0 && job.paths().size() == owners.size() &&
        std::ranges::all_of(job.paths(), [](const auto& path) { return bool(path); }))
      first_paths_ms = latency.nsecsElapsed() / 1e6;
    QThread::msleep(1);
  }
  const double refined_ms = latency.nsecsElapsed() / 1e6;
  check(!job.busy() && !job.failed() && job.paths().size() == owners.size() &&
      std::ranges::all_of(job.paths(), [](const auto& path) { return path && !path->limited; }),
      "full selected paths refine within 60 seconds without sampling limits");
  wait(700);
  check(externally_composed_native_widget(*this).save(output + "/long-range.png"), "native long-range capture");
  QFile csv(output + "/samples.csv");
  if (!check(csv.open(QIODevice::WriteOnly), "sample output")) { QApplication::exit(1); return; }
  csv.write("phase,iteration,interaction_ms,evaluator_ms,renderer_last_ms,overlay_last_ms,frames,path_misses,items_rebuilt,private_bytes,command_ms,shell_refresh_ms,event_pump_ms,request_capture_ms,request_poll_ms,request_captures\n");
  QJsonObject phases;
  const double memory_before = memory();
  const auto settle = [&] {
    QElapsedTimer timer; timer.start();
    while (job.busy() && timer.elapsed() < 60000) wait(2);
    return check(!job.busy() && !job.failed() && job.paths().size() == owners.size() &&
        std::ranges::all_of(job.paths(), [](const auto& path) { return path && !path->limited; }),
        "audition paths refine within 60 seconds without sampling limits");
  };
  AnimationProcedure audition = profile;
  audition.family = MotionFamily::elastic;
  std::int32_t audition_original_frame{};
  for (int phase = 0; phase < 3; ++phase) {
    if (phase == 2) {
      check(editor_.session.set_selection(owners, owners.front()).ok, "audition selection");
      const auto* track = editor_.session.document().find_base_animation_track(owners.front(), kTransformPositionX);
      check(track && editor_.timeline.select_timeline_key({track->id, track->keys.front().id}).ok,
          "audition interval selection");
      sync_panels(); settle();
      const auto original_paths = job.paths();
      audition_original_frame = editor_.timeline.current_frame();
      check(editor_.motion.begin_motion_audition(audition, MotionKeySide::outgoing).ok &&
          editor_.motion.motion_audition_active(), "begin procedural audition");
      sync_panels();
      if (settle() && original_paths.size() == owners.size()) {
        check(job.paths().front() != original_paths.front(), "audition invalidates affected trajectory");
        for (std::size_t owner = 1; owner < owners.size(); ++owner)
          check(job.paths()[owner] == original_paths[owner], "audition retains unrelated selected trajectories");
      }
      wait(700);
      check(externally_composed_native_widget(*this).save(output + "/live-audition.png"),
          "native live-audition capture");
    }
    std::vector<double> interaction, evaluation, renderer;
    std::vector<double> command, shell_refresh, event_pump, request_capture, request_poll;
    std::vector<double> path_misses, items_rebuilt, frames_presented;
    int inactive_window_samples = 0, unexposed_window_samples = 0;
    QJsonObject section_samples;
    QJsonObject render_stage_samples;
    QJsonArray motion_line_samples;
    const bool trace_events = arguments.contains("--motion-path-ui-events");
    MotionPathUiEventTrace event_trace;
    if (trace_events) {
      event_trace.events.reserve(MotionPathUiEventTrace::capacity);
      event_trace.stages.reserve(MotionPathUiEventTrace::capacity);
    }
    QJsonObject ui_event_samples;
    const char* name = phase == 0 ? "scrub" : phase == 1 ? "selection" : "audition";
    for (int i = -10; i < 120; ++i) {
      const auto retained = job.paths();
      const auto eval_before = editor_.frame.metrics();
      const auto render_before = canvas_->metrics();
      const auto paths_before = canvas_->motion_path_request_metrics();
      QElapsedTimer timer; timer.start();
      if (phase == 0) check(editor_.timeline.set_current_frame(((i + 10) * 79) % 10001).ok, "scripted scrub");
      else if (phase == 2) (void)editor_.motion.tick_motion_audition((i + 11) * 79.0 / 24.0);
      else check(editor_.session.set_selection(i % 2 == 0 ? owners : std::vector<Uuid>{owners.front()},
          owners.front()).ok, "scripted selection");
      const double command_ms = timer.nsecsElapsed() / 1e6;
      QJsonObject sections;
      // Match desktop_footer_setup.inc: timeline scrubs retain value widgets;
      // audition playback submits the canvas and refreshes transport only.
      if (phase == 0) sync_panels({.section_timings = &sections, .value_preview = true});
      else if (phase == 2) { canvas_->submit_scene(&sections); timeline_->transport()->refresh(); }
      else sync_panels({.section_timings = &sections});
      const double refreshed_ms = timer.nsecsElapsed() / 1e6;
      if (trace_events) {
        event_trace.events.clear(); event_trace.stages.clear();
        MotionPathUiEventTrace::active = &event_trace;
      }
      QApplication::processEvents();
      const double elapsed = timer.nsecsElapsed() / 1e6;
      if (trace_events) MotionPathUiEventTrace::active = nullptr;
      const auto paths = canvas_->motion_path_request_metrics();
      const auto eval = editor_.frame.metrics();
      const auto render = canvas_->metrics();
      const auto frames = render.frames_presented - render_before.frames_presented;
      if (phase == 0) check(!job.busy() && job.paths() == retained, "scrubbing reuses completed trajectories");
      if (phase == 2) check(editor_.motion.motion_audition_active() && !job.busy() && job.paths() == retained,
          "audition playback reuses completed trajectories");
      if (i >= 0) {
        inactive_window_samples += !isActiveWindow();
        unexposed_window_samples += !windowHandle() || !windowHandle()->isExposed();
        if (trace_events) {
          check(!event_trace.overflow && !event_trace.stage_overflow, "UI event attribution stays within its bounded capture");
          QJsonObject totals;
          for (const auto& event : event_trace.events) {
            const auto receiver = QString("%1/%2/%3/depth-%4").arg(event.type)
                .arg(QString::fromUtf8(event.receiver_class), event.receiver_name).arg(event.depth);
            totals.insert(receiver, totals.value(receiver).toDouble() + (event.end_ns - event.begin_ns) / 1e6);
          }
          for (const auto& stage : event_trace.stages) {
            const auto name = QStringLiteral("stage/") + QString::fromUtf8(stage.name);
            totals.insert(name, totals.value(name).toDouble() + (stage.end_ns - stage.begin_ns) / 1e6);
          }
          for (auto it = totals.constBegin(); it != totals.constEnd(); ++it) {
            auto samples = ui_event_samples.value(it.key()).toArray();
            samples.append(it.value()); ui_event_samples.insert(it.key(), samples);
          }
        }
        if (frames == 1 && render.last_render_stages.enabled) {
          const auto& stages = render.last_render_stages;
          QJsonObject measured{{"prepare", stages.prepare_ms},
              {"display", stages.display_ms}, {"motion_lines", stages.motion_lines_ms},
              {"motion_markers", stages.motion_markers_ms}, {"flush", stages.flush_ms},
              {"present", stages.present_ms}, {"overlay", render.last_overlay_duration_ms}};
          if (stages.motion_line_attribution_enabled) {
            measured.insert("motion_line_prepare", stages.motion_line_prepare_ms);
            measured.insert("motion_line_submit", stages.motion_line_submit_ms);
            // Original iteration IDs retain gaps from excluded multi-present
            // interactions. Counts are not millisecond stages.
            motion_line_samples.append(QJsonObject{{"iteration", i},
                {"prepare_ms", stages.motion_line_prepare_ms},
                {"submit_ms", stages.motion_line_submit_ms},
                {"motion_lines_ms", stages.motion_lines_ms}, {"flush_ms", stages.flush_ms},
                {"segments", static_cast<qint64>(stages.motion_line_segments)},
                {"chunks", static_cast<qint64>(stages.motion_line_chunks)},
                {"straight_chunks", static_cast<qint64>(stages.motion_line_straight_chunks)},
                {"draws", static_cast<qint64>(stages.motion_line_draws)},
                {"batches", static_cast<qint64>(stages.motion_line_batches)}});
            check(stages.motion_line_straight_chunks <= stages.motion_line_chunks &&
                stages.motion_line_draws <= stages.motion_line_chunks &&
                stages.motion_line_draws == stages.motion_line_batches &&
                stages.motion_line_draws <= job.paths().size() &&
                stages.motion_line_segments <= stages.motion_line_chunks * 64 &&
                (stages.motion_line_chunks == 0 || stages.motion_line_draws > 0),
                "motion-line attribution counts respect single-path submission accounting");
          }
          for (auto it = measured.constBegin(); it != measured.constEnd(); ++it) {
            auto samples = render_stage_samples.value(it.key()).toArray();
            samples.append(it.value());
            render_stage_samples.insert(it.key(), samples);
          }
        }
        for (auto it = sections.constBegin(); it != sections.constEnd(); ++it) {
          auto samples = section_samples.value(it.key()).toArray();
          samples.append(it.value());
          section_samples.insert(it.key(), samples);
        }
        interaction.push_back(elapsed);
        command.push_back(command_ms);
        shell_refresh.push_back(refreshed_ms - command_ms);
        event_pump.push_back(elapsed - refreshed_ms);
        request_capture.push_back(paths.capture_ms - paths_before.capture_ms);
        request_poll.push_back(paths.request_poll_ms - paths_before.request_poll_ms);
        evaluation.push_back(eval.cumulative_duration_ms - eval_before.cumulative_duration_ms);
        path_misses.push_back(eval.path_misses-eval_before.path_misses);
        items_rebuilt.push_back(eval.scene_items_rebuilt-eval_before.scene_items_rebuilt);
        frames_presented.push_back(frames);
        if (frames == 1) renderer.push_back(render.last_renderer_duration_ms);
        csv.write(QString("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11,%12,%13,%14,%15,%16\n").arg(name).arg(i)
            .arg(elapsed, 0, 'f', 6).arg(evaluation.back(), 0, 'f', 6)
            .arg(frames == 1 ? render.last_renderer_duration_ms : -1.0, 0, 'f', 6)
            .arg(frames == 1 ? render.last_overlay_duration_ms : -1.0, 0, 'f', 6)
            .arg(frames).arg(eval.path_misses - eval_before.path_misses)
            .arg(eval.scene_items_rebuilt - eval_before.scene_items_rebuilt).arg(memory(), 0, 'f', 0)
            .arg(command.back(), 0, 'f', 6).arg(shell_refresh.back(), 0, 'f', 6)
            .arg(event_pump.back(), 0, 'f', 6).arg(request_capture.back(), 0, 'f', 6)
            .arg(request_poll.back(), 0, 'f', 6).arg(paths.captures - paths_before.captures).toUtf8());
      }
      wait(17);
    }
    const auto p95 = [](std::vector<double> values) {
      if (values.empty()) return -1.0;
      std::ranges::sort(values);
      return values[static_cast<std::size_t>(std::ceil(values.size() * .95)) - 1];
    };
    QJsonObject section_p95;
    QJsonObject render_stage_p95;
    QJsonObject ui_event_p95;
    for (auto it = ui_event_samples.constBegin(); it != ui_event_samples.constEnd(); ++it) {
      std::vector<double> values;
      for (const auto value : it.value().toArray()) values.push_back(value.toDouble());
      ui_event_p95.insert(it.key(), p95(std::move(values)));
    }
    for (auto it = render_stage_samples.constBegin(); it != render_stage_samples.constEnd(); ++it) {
      std::vector<double> values;
      for (const auto value : it.value().toArray()) values.push_back(value.toDouble());
      render_stage_p95.insert(it.key(), p95(std::move(values)));
    }
    for (auto it = section_samples.constBegin(); it != section_samples.constEnd(); ++it) {
      std::vector<double> values;
      for (const auto value : it.value().toArray()) values.push_back(value.toDouble());
      section_p95.insert(it.key(), p95(std::move(values)));
    }
    phases.insert(name, QJsonObject{{"interaction_p95_ms", p95(interaction)},
        {"inactive_window_samples", inactive_window_samples},
        {"unexposed_window_samples", unexposed_window_samples},
        // Nested Paint spans are included in their enclosing UpdateRequest;
        // depths must not be summed. Events below 0.1 ms are not recorded.
        {"ui_event_totals_ms", ui_event_samples},
        {"ui_event_observed_p95_ms", ui_event_p95},
        {"render_stage_single_frame_p95_ms", render_stage_p95},
        {"render_stage_single_frame_samples_ms", render_stage_samples},
        {"motion_line_attribution_single_frame_samples", motion_line_samples},
        {"refresh_section_p95_ms", section_p95}, {"refresh_section_samples_ms", section_samples},
        {"command_p95_ms", p95(command)}, {"shell_refresh_p95_ms", p95(shell_refresh)},
        {"event_pump_p95_ms", p95(event_pump)}, {"request_capture_p95_ms", p95(request_capture)},
        {"request_poll_p95_ms", p95(request_poll)},
        {"path_misses_p95",p95(path_misses)}, {"scene_items_rebuilt_p95",p95(items_rebuilt)},
        {"frames_presented_p95",p95(frames_presented)},
        {"evaluator_p95_ms", p95(evaluation)}, {"renderer_single_frame_p95_ms", p95(renderer)},
        {"renderer_sample_count", static_cast<int>(renderer.size())}});
  }
  csv.close();
  QFile edits(output + "/repeated-edits.csv");
  if (!check(edits.open(QIODevice::WriteOnly), "repeated edit output")) { QApplication::exit(1); return; }
  edits.write("batch,edits,elapsed_ms,private_bytes_active,private_bytes_settled,private_bytes_after_deferred_delete,widgets_before_deferred_delete,widgets_after_deferred_delete\n");
  QJsonObject memory_batches;
  QJsonObject deletion_batches;
  const auto initial_widgets = widget_snapshot();
  // processEvents in this long callback does not service DeferredDelete like a
  // normal top-level event loop. Measure its backlog separately from path work.
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  const auto initial_drained_widgets = widget_snapshot();
  const auto initial_renderer = initial_drained_widgets.value("renderer").toObject();
  bool stable_presenter = true, no_extra_readbacks = true, no_effect_surface_churn = true;
  const double edits_memory_before = memory();
  // The selection phase intentionally records selection history. Preview edits
  // must preserve the history at their own boundary, after that phase.
  const auto history_before = editor_.session.undo_size();
  for (int batch = 0; batch < edit_batches; ++batch) {
    QElapsedTimer timer; timer.start();
    for (int edit = 0; edit < 100; ++edit) {
      audition.family = edit % 2 ? MotionFamily::elastic : MotionFamily::bounce;
      audition.amount = 0.5 + ((batch * 100 + edit) % 600) / 600.0;
      check(editor_.motion.begin_motion_audition(audition, MotionKeySide::outgoing).ok,
          "repeated procedural preview edit");
      // MotionPresetPanel's non-model preview callback uses this same route.
      canvas_->submit_scene(); timeline_->transport()->refresh(); wait(17);
    }
    const double active_memory = memory();
    if (settle()) {
      const auto input = MotionPathCache::input(editor_.motion.animation_display_document(), owners.front());
      check(std::ranges::all_of(job.paths().front()->samples, [&](const auto& sample) {
        const auto expected = MotionPathCache::pivot(input, sample.frame);
        return sample.valid && expected && std::hypot(sample.world.x - expected->x,
            sample.world.y - expected->y) < 1e-7;
      }), "settled trajectory matches latest audition, not stale preview");
    }
    wait(250);
    const double settled_memory = memory();
    const double elapsed_ms = timer.nsecsElapsed() / 1e6;
    const auto before_delete = widget_snapshot();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    const auto after_delete = widget_snapshot();
    const auto renderer = after_delete.value("renderer").toObject();
    for (const auto* key : {"generation", "resize_commits", "active_generations", "swap_chain_buffers"})
      stable_presenter &= renderer.value(key) == initial_renderer.value(key);
    for (const auto* key : {"interactive_readbacks", "explicit_sample_readbacks"})
      no_extra_readbacks &= renderer.value(key) == initial_renderer.value(key);
    no_effect_surface_churn &= renderer.value("effect_surface_allocations") ==
        initial_renderer.value("effect_surface_allocations");
    check(stable_presenter && canvas_->renderer_healthy(), "repeated edits retain the healthy presenter generation");
    check(no_extra_readbacks, "repeated edits do not introduce pixel readbacks");
    check(no_effect_surface_churn, "motion-only repeated edits do not allocate effect surfaces");
    deletion_batches.insert(QString::number(batch), QJsonObject{
        {"before_deferred_delete", before_delete}, {"after_deferred_delete", after_delete}});
    check(active_memory >= 0 && settled_memory >= 0, "process private memory available");
    memory_batches.insert(QString::number(batch), settled_memory);
    edits.write(QString("%1,100,%2,%3,%4,%5,%6,%7\n").arg(batch)
        .arg(elapsed_ms, 0, 'f', 6)
        .arg(active_memory, 0, 'f', 0).arg(settled_memory, 0, 'f', 0)
        .arg(after_delete.value("private_bytes").toDouble(), 0, 'f', 0)
        .arg(before_delete.value("widgets").toInt()).arg(after_delete.value("widgets").toInt()).toUtf8());
    edits.flush();
    check(DocumentCodec::encode(editor_.session.document()) == source && editor_.session.undo_size() == history_before,
        "repeated previews preserve authored intent and history");
  }
  edits.close();
  editor_.motion.end_motion_audition(); sync_panels(); settle();
  check(!editor_.motion.motion_audition_active() && editor_.timeline.current_frame() == audition_original_frame &&
      DocumentCodec::encode(editor_.motion.animation_display_document()) == source,
      "cancel audition restores source and playhead");
  const double memory_after = memory();
  check(editor_.session.set_selection(owners, owners.front()).ok &&
      editor_.motion.set_motion_path_range(MotionPathRange{0, 240}).ok && editor_.timeline.set_current_frame(120).ok,
      "dense timing-dot range");
  sync_panels(); latency.restart();
  while (job.busy() && latency.elapsed() < 60000) wait(2);
  check(!job.busy() && !job.failed(), "dense range refinement");
  wait(700);
  check(externally_composed_native_widget(*this).save(output + "/dense-dots.png"), "native dense-dot capture");
  check(DocumentCodec::encode(editor_.session.document()) == source, "inspection preserves authored document");
  QJsonObject report{{"passed", passed}, {"performance_accepted", false},
      {"platform", motion_path_platform_metadata(*this)},
      {"initial_submission_ms", submission_ms}, {"first_complete_paths_ms", first_paths_ms},
      {"submission_capture_ms", submission_paths.capture_ms - submission_before.capture_ms},
      {"submission_request_poll_ms", submission_paths.request_poll_ms - submission_before.request_poll_ms},
      {"full_refinement_ms", refined_ms}, {"private_bytes_before", memory_before},
      {"private_bytes_after", memory_after}, {"phases", phases},
      {"repeated_preview_edits", edit_batches * 100}, {"edits_private_bytes_before", edits_memory_before},
      {"widgets_before_initial_deferred_delete", initial_widgets},
      {"widgets_after_initial_deferred_delete", initial_drained_widgets},
      {"deferred_delete_batches", deletion_batches},
      {"memory_diagnostic", "Explicit DeferredDelete delivery before edits and after each settled batch; widget census and deletion outside batch timings. Amount repeats every 600 edits. Process private bytes include allocator retention, not live allocation attribution."},
      {"edits_private_bytes_settled", memory_batches}, {"memory_steady_state_accepted", false},
      {"resource_checks", QJsonObject{{"stable_presenter_generation", stable_presenter},
          {"no_extra_pixel_readbacks", no_extra_readbacks}, {"no_effect_surface_churn", no_effect_surface_churn}}},
      {"resource_measurement", "Settled snapshots use existing presenter generation/allocation counters and Skia cache usage, plus process handles or Linux descriptors and glibc heap state. Queries occur outside interaction timings. GPU heap usage may include other processes; allocator totals do not measure allocation-event churn."},
      {"refresh_routes", "Production routes: scrub retains sampled-value widgets; selection refreshes the full shell; audition and repeated preview edits submit canvas plus transport."},
      {"measurement", "Command, production refresh callback and event pump are disjoint wall times; request capture (display intent, input, pivots, range) and request/poll are nested cumulative UI times, not additive. Not input-to-present or worker time. Captures outside timings."},
      {"unmeasured", "allocation churn; committed handle drag; per-node branch identity; input-to-present"},
      {"qt_build_cpu", QSysInfo::buildCpuArchitecture()}, {"kernel", QSysInfo::kernelVersion()},
      {"window_width", width()}, {"window_height", height()}, {"dpr", devicePixelRatioF()},
      {"screen_hz", screen()->refreshRate()}};
  QFile result(output + "/report.json");
  check(result.open(QIODevice::WriteOnly), "report output");
  if (result.isOpen()) check(result.write(QJsonDocument(report).toJson()) > 0, "report write");
  QApplication::exit(passed ? 0 : 1);
}

void DesktopHarnessWindow::run_node_graph_stress(const QString& output) {
  if (QApplication::arguments().contains("--node-graph-viewer")) {
    run_node_graph_viewer_smoke(output); return;
  }
  if (QApplication::arguments().contains("--node-graph-modeling")) {
    run_node_graph_modeling_stress(output); return;
  }
  using namespace vecto::core;
  using K = PropertyGraphNodeKind;
  smoke_ = true; bool passed = true;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { passed = false; std::fprintf(stderr, "Node graph: %s\n", message); }
    return ok;
  };
  check(QDir().mkpath(output), "evidence directory");
  auto document = Document::make_new();
  check(document.set_artboard_timeline(document.artboard().id, 30, 0, 119), "fixture timeline");
  std::vector<NodeGraphRef> graphs; std::vector<Uuid> noises;
  std::size_t node_count{};
  for (int i = 0; i < 32; ++i) {
    const double x = 150 + (i % 8) * 140, y = 160 + (i / 8) * 170;
    const auto owner = document.create_rectangle(Point{x, y});
    NodeGraphTag graph; graph.id = make_uuid_v7(); graph.name = "Noise motion " + std::to_string(i + 1);
    const auto add = [&](K kind) -> PropertyGraphNode& {
      PropertyGraphNode n; n.id = make_uuid_v7(); n.kind = kind; n.input_values = graph_input_defaults(kind);
      n.position = {double(graph.nodes.size() % 4) * 270, double(graph.nodes.size() / 4) * 370};
      graph.nodes.push_back(n); return graph.nodes.back();
    };
    const auto write = [&](const Uuid& input, std::string_view property) {
      auto& n = add(K::write_property); n.inputs[0] = input; n.input_properties = {std::string(property)};
    };
    auto& noise = add(K::noise); noise.input_values = {double(i * 7), 31, 100, 100};
    noise.noise.seed = 19; noise.noise.speed = i % 2 ? 0 : .3; noises.push_back(noise.id);
    auto& map = add(K::map_range); map.inputs[0] = noises.back(); map.input_values = {0, 0, 1, x - 30, x + 30}; const auto mapped = map.id;
    auto& size = add(K::map_range); size.inputs[0] = noises.back(); size.input_values = {0, 0, 1, 48, 72}; const auto size_id = size.id;
    write(size_id, kPrimitiveWidth);
    auto& color = add(K::color); color.input_values = {.12 + (i % 3) * .15, .3, .55, 1}; const auto color_id = color.id;
    write(color_id, kBaseFillColor);
    const auto read_id = add(K::read_animated).id;
    auto& extract = add(K::vector_y); extract.inputs[0] = read_id; extract.input_outputs = {std::string(kGraphPosition)}; const auto y_id = extract.id;
    auto& offset = add(K::add); offset.inputs[0] = y_id; offset.input_values[1] = 2; const auto offset_id = offset.id;
    auto& position = add(K::vector2); position.inputs[0] = mapped; position.inputs[1] = offset_id; const auto position_id = position.id;
    write(position_id, kGraphPosition);
    if (!graphs.empty()) {
      auto& previous = add(K::read_result);
      previous.reference = {true, graphs.back().owner, {}}; const auto previous_id = previous.id;
      auto& x_value = add(K::vector_x); x_value.inputs[0] = previous_id; x_value.input_outputs = {std::string(kGraphPosition)}; const auto x_id = x_value.id;
      auto& scale = add(K::multiply); scale.inputs[0] = x_id; scale.input_values[1] = .01; const auto scale_id = scale.id;
      write(scale_id, kTransformRotation);
    }
    graphs.push_back({owner, graph.id}); node_count += graph.nodes.size();
    check(document.replace_node_graphs(owner, {graph}), "fixture graph");
    check(document.upsert_animation_key(owner, std::string(kTransformPositionY), 0, y, AnimationInterpolation::linear).has_value() &&
        document.upsert_animation_key(owner, std::string(kTransformPositionY), 119, y + 20, AnimationInterpolation::linear).has_value(), "fixture animation");
  }
  const auto fixture = std::filesystem::path((output + "/workload.vecto").toStdU16String());
  if (!check(DocumentCodec::write_atomic(fixture, document).ok && editor_.session.open(fixture).ok, "open fixed workload")) { QApplication::exit(1); return; }
  resize(1600, 1000); apply_layout(); raise(); activateWindow(); sync_panels(); canvas_->fit_canvas(); QApplication::processEvents();
  auto& playback = PlaybackCache::instance(); const auto previous_mode = playback.preferences().mode;
  playback.set_mode(PlaybackCacheMode::off); editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive);
  check(editor_.session.select(graphs.front().owner, SelectionGesture::replace).ok, "parameter owner selection");
  const auto p95 = [](std::vector<double> values) {
    std::ranges::sort(values); return values.empty() ? 0.0 : values[std::min(values.size() - 1, std::size_t(std::ceil(values.size() * .95) - 1))];
  };
  QJsonArray phases;
  const auto replay = [&](const char* name, bool scrub, bool drag) {
    std::vector<double> graph_ms, evaluation_ms, frame_ms, command_ms, refresh_ms, submit_ms, events_ms;
    std::vector<double> wait_ms, acquire_ms, flush_ms, present_ms, prepare_ms, display_ms;
    std::uint64_t hits{}, misses{}, compiles{}, invalidated{};
    const auto start_paths = editor_.frame.metrics().source_path_evaluations;
    if (drag) check(editor_.session.begin_transaction("Graph parameter drag").ok, "parameter drag begin");
    QElapsedTimer phase; phase.start();
    for (int i = 0; i < 120 && (i < 12 || phase.elapsed() < 10000); ++i) {
      QElapsedTimer whole; whole.start();
      const auto generation = editor_.frame.metrics().scene_publications;
      if (drag) {
        const AnimationPropertyAddress address{graphs.front().owner, graph_input_property(graphs.front().tag, noises.front(), 0)};
        check(editor_.node_graphs.edit_graph_values({address}, double(i) * .25).ok, "parameter drag sample");
      } else check(editor_.timeline.set_current_frame(scrub ? (i * 37) % 120 : i, true).ok, "timeline sample");
      command_ms.push_back(whole.nsecsElapsed() / 1e6);
      const auto& evaluation = editor_.node_graphs.graph_evaluation();
      check(evaluation.diagnostics.empty(), "valid graph sample");
      graph_ms.push_back(evaluation.duration_ms); hits += evaluation.cache_hits; misses += evaluation.operations; compiles += evaluation.topology_compiles;
      if (const auto* sampled = editor_.frame.sampled_document()) invalidated += sampled->last_changed_nodes().size();
      const auto& metrics = editor_.frame.metrics();
      evaluation_ms.push_back(metrics.scene_publications != generation ? metrics.last_duration_ms : 0);
      QElapsedTimer stage; stage.start(); timeline_->transport()->refresh(); refresh_ms.push_back(stage.nsecsElapsed() / 1e6);
      QJsonObject sections;
      stage.restart(); canvas_->submit_scene(&sections); submit_ms.push_back(stage.nsecsElapsed() / 1e6);
      wait_ms.push_back(sections.value("canvas_submit_present_wait").toDouble());
      const auto& render = canvas_->metrics().last_render_stages;
      if (render.enabled) {
        acquire_ms.push_back((render.acquire_image.end_ns - render.acquire_image.begin_ns) / 1e6);
        flush_ms.push_back(render.flush_ms); present_ms.push_back(render.present_ms);
        prepare_ms.push_back(render.prepare_ms); display_ms.push_back(render.display_ms);
      }
      stage.restart(); QApplication::processEvents(); events_ms.push_back(stage.nsecsElapsed() / 1e6);
      frame_ms.push_back(whole.nsecsElapsed() / 1e6);
    }
    if (drag) check(editor_.session.commit_transaction().ok, "parameter drag commit");
    phases.append(QJsonObject{{"phase", name}, {"samples", int(frame_ms.size())}, {"graph_p95_ms", p95(graph_ms)},
        {"scene_evaluator_p95_ms", p95(evaluation_ms)}, {"command_to_present_p95_ms", p95(frame_ms)},
        {"command_p95_ms", p95(command_ms)}, {"ui_refresh_p95_ms", p95(refresh_ms)},
         {"render_submit_p95_ms", p95(submit_ms)}, {"event_pump_p95_ms", p95(events_ms)},
         {"render_stages_enabled", !acquire_ms.empty()}, {"present_slot_wait_p95_ms", p95(wait_ms)},
         {"acquire_image_p95_ms", p95(acquire_ms)}, {"flush_submit_p95_ms", p95(flush_ms)},
         {"queue_present_p95_ms", p95(present_ms)}, {"render_prepare_p95_ms", p95(prepare_ms)}, {"render_display_p95_ms", p95(display_ms)},
        {"operation_cache_hits", double(hits)}, {"operation_cache_misses", double(misses)}, {"topology_compiles", double(compiles)},
        {"invalidated_owner_samples", double(invalidated)}, {"source_path_evaluations", double(editor_.frame.metrics().source_path_evaluations - start_paths)}});
    check(p95(frame_ms) < 1000.0 / 60, "60 Hz command-to-present budget");
    check(compiles == 0, "numeric/time edits preserve compiled topology");
  };
  replay("playback", false, false); replay("scrubbing", true, false); replay("parameter-drag", false, true);
  const auto publications = editor_.frame.metrics().scene_publications;
  auto layout = *node_graph(editor_.session.document(), graphs.front()); layout.nodes.front().position.x += 30;
  check(editor_.node_graphs.replace_node_graph(graphs.front(), layout, true).ok && editor_.frame.metrics().scene_publications == publications, "layout does not reevaluate scene");
  GraphEvaluationCache cache;
  const auto sampled = *editor_.frame.sampled_document();
  (void)evaluate_node_graphs(sampled, 40, &editor_.session.document(), &cache);
  const auto stable = evaluate_node_graphs(sampled, 41, &editor_.session.document(), &cache);
  check(stable.operations >= 16 && stable.operations <= 64 && stable.cache_hits >= 127 && stable.topology_compiles == 0,
      "only timed noise and its changed dependents recompute");
  QJsonObject report{{"passed", passed}, {"objects", 32}, {"graph_nodes", int(node_count)}, {"frame_start", 0}, {"frame_end", 119}, {"fps", 30},
      {"noise_seed", 19}, {"noise_frequency", 3}, {"noise_octaves", 4}, {"noise_roughness", .5}, {"animated_noise_nodes", 16}, {"noise_speed", .3},
      {"topology", "Noise -> Map Range -> X/width; static Color -> fill; Animated Y -> Add -> Y; previous-object Result X -> Multiply -> rotation"},
      {"phases", phases}, {"stable_operations", int(stable.operations)}, {"stable_cache_hits", int(stable.cache_hits)},
      {"platform", motion_path_platform_metadata(*this)},
      {"measurement", "Production command-to-present on the native desktop; playback cache off. Up to 120 samples per phase; stop after 10 seconds with at least 12 samples. Scrub frame=(sample*37)%120. Drag changes first noise X by .25 per sample in one transaction. Physical input latency and GPU execution time are not measured."}};
  playback.set_mode(previous_mode);
  QFile result(output + "/report.json"); check(result.open(QIODevice::WriteOnly) && result.write(QJsonDocument(report).toJson()) > 0, "report output");
  QApplication::exit(passed ? 0 : 1);
}

}  // namespace vecto_desktop
