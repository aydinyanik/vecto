#include "desktop_harness_window.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "node_graph_canvas.hpp"
#include "node_graph_canvas_cards.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include <numeric>
#include <optional>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto_desktop {

void DesktopHarnessWindow::run_node_graph_modeling_stress(const QString& output) {
  using namespace vecto::core;
  using vecto::ui::windows::MotionPathUiEventTrace;
  smoke_ = true;
  canvas_->enable_motion_path_diagnostics();
  QStringList failures;
  const auto check = [&](bool ok, const char* message) {
    if (!ok && !failures.contains(message)) {
      failures.append(message); std::fprintf(stderr, "Node modeling: %s\n", message);
    }
    return ok;
  };
  if (!check(QDir().mkpath(output), "evidence directory")) { QApplication::exit(1); return; }
  const auto path = [&](const char* name) { return std::filesystem::path((output + "/" + name).toStdU16String()); };
  const auto pump_events = [] {
    QApplication::processEvents();
    // This long-running callback must deliver the deletions normally serviced
    // between top-level UI events, as in the existing motion-path stress runner.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  };
  const auto wait = [&](int ms) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < ms) { pump_events(); QThread::msleep(1); }
  };
  const auto make = [&](std::string_view type, Point position) {
    PropertyGraphNode node; node.id = make_uuid_v7(); node.position = position;
    check(configure_graph_native(node, type), "native modeling defaults"); return node;
  };
  const auto set = [](PropertyGraphNode& node, std::string_view field, AnimationValue value) {
    node.native_values[graph_native_property_index(node, field)] = std::move(value);
  };
  auto document = Document::make_new();
  check(document.set_artboard_timeline(document.artboard().id, 30, 0, 239), "fixture timeline");
  std::vector<NodeGraphRef> graphs;
  constexpr std::size_t operations_per_branch = 16;
  constexpr auto changed_operations = operations_per_branch - 2, total_operations = 8 * operations_per_branch;
  std::vector<std::array<Uuid, operations_per_branch>> operation_ids;
  for (int i = 0; i < 8; ++i) {
    const auto owner = document.create_rectangle(Point{480. + (i % 4) * 300, 380. + (i / 4) * 320});
    NodeGraphTag graph; graph.id = make_uuid_v7(); graph.name = "Modeling branch " + std::to_string(i + 1);
    auto a = make("rectangle", {0, 0}), b = make("rectangle", {0, 340});
    auto transform = make(kGraphTransform, {380, 340}), blend = make("blend_geometry", {760, 0});
    auto boolean = make("boolean_geometry", {1140, 0});
    auto trim = make("trim_curve", {1520, 0}); set(trim, kTrimStart, .1); set(trim, kTrimEnd, .9);
    auto stroke = make("expand_stroke", {1900, 0}); set(stroke, "stroke_width", 6.);
    auto resampler = make("resampler", {2280, 0}); set(resampler, kResampleSpacing, 8.);
    set(resampler, kResampleMode, std::string{"uniform"});
    auto subdivide = make("subdivide", {2660, 0});
    auto reverse = make("reverse_curve", {3040, 0});
    auto weld = make("weld", {3420, 0});
    auto bridge = make("bridge", {3800, 0});
    auto close = make("close_gaps", {4180, 0});
    auto symmetry = make("symmetry", {4560, 0});
    auto cloner = make("cloner", {4940, 0});
    auto bend = make("bend", {5320, 0}); set(bend, kBendStrength, 60.);
    set(bend, kBendAxis, std::string{"vertical"}); set(bend, kBendWidth, 600.); set(bend, kBendHeight, 600.);
    set(bend, kTransformPositionX, -300.); set(bend, kTransformPositionY, -300.);
    set(cloner, kClonerDistribution, std::int64_t{1}); set(cloner, kClonerRadialCount, std::int64_t{256}); set(cloner, kClonerRadialRadius, 300.);
    set(a, kPrimitiveWidth, 200.); set(a, kPrimitiveHeight, 100.);
    set(b, kPrimitiveWidth, 100.); set(b, kPrimitiveHeight, 160.);
    set(transform, kGraphTransformPositionX, 60.); set(boolean, kBooleanMode, std::string{"difference"});
    transform.inputs[0] = b.id; blend.inputs[0] = a.id; blend.inputs[1] = transform.id;
    boolean.inputs[0] = blend.id; boolean.inputs[1] = transform.id;
    trim.inputs[0] = boolean.id; stroke.inputs[0] = trim.id;
    resampler.inputs[0] = stroke.id;
    subdivide.inputs[0] = resampler.id;
    reverse.inputs[0] = subdivide.id;
    weld.inputs[0] = reverse.id;
    bridge.inputs[0] = weld.id;
    close.inputs[0] = bridge.id;
    symmetry.inputs[0] = close.id;
    cloner.inputs[0] = symmetry.id;
    bend.inputs[0] = cloner.id;
    PropertyGraphNode sink; sink.id = make_uuid_v7(); sink.kind = PropertyGraphNodeKind::output_geometry;
    sink.position = {5700, 0}; sink.inputs[0] = bend.id;
    graph.nodes = {a, b, transform, boolean, stroke, sink, trim, resampler, subdivide, reverse, weld, bridge, close, symmetry, cloner, blend, bend};
    graphs.push_back({owner, graph.id}); operation_ids.push_back({a.id, b.id, transform.id, boolean.id, stroke.id, trim.id, resampler.id, subdivide.id, reverse.id, weld.id, bridge.id, close.id, symmetry.id, cloner.id, blend.id, bend.id});
    check(document.replace_node_graphs(owner, {graph}), "fixture graph");
  }
  const AnimationPropertyAddress address{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, operation_ids.front()[2], kGraphTransformPositionX)};
  check(document.upsert_animation_key(address.owner, address.property, 0, 30., AnimationInterpolation::linear).has_value() &&
      document.upsert_animation_key(address.owner, address.property, 239, 89.75, AnimationInterpolation::linear).has_value(), "fixture keys");
  const auto* track = document.find_base_animation_track(address.owner, address.property);
  if (!check(track != nullptr, "fixture track")) { QApplication::exit(1); return; }
  const auto track_id = track->id;
  check(document.set_animation_track_enabled(track_id, false), "preview starts with track disabled");
  if (!check(DocumentCodec::write_atomic(path("workload.vecto"), document).ok && editor_.session.open(path("workload.vecto")).ok,
      "save and reopen frozen workload")) { QApplication::exit(1); return; }
  auto& playback = PlaybackCache::instance(); const auto previous_mode = playback.preferences().mode;
  playback.set_mode(PlaybackCacheMode::off);
  resize(1600, 1000); workspace_.animation_mode = true; workspace_.timeline_expanded = true; workspace_.timeline_height = 530;
  apply_layout(); raise(); activateWindow();
  check(editor_.session.select(graphs.front().owner, SelectionGesture::replace).ok, "parameter owner selection");
  timeline_->transport()->setNodeGraph(graphs.front()); sync_panels(); canvas_->fit_canvas();
  if (auto* frame = findChild<QPushButton*>("nodeGraphFrameAll")) frame->click();
  editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive); canvas_->submit_scene(); wait(250);
  const double zoom = canvas_->zoom_scale();
  const auto snapshot = [&] {
    const auto metrics = canvas_->metrics(); const auto resources = canvas_->renderer_resources(true);
    auto result = motion_path_process_resources();
    result.insert("private_bytes", double(motion_path_private_bytes()));
    result.insert("live_widgets", QApplication::allWidgets().size());
    result.insert("undo_entries", double(editor_.session.undo_size()));
    result.insert("effect_surface_allocations", double(metrics.effect_surface_allocations));
    result.insert("evaluator_surface_allocations", double(editor_.frame.metrics().surface_allocations));
    result.insert("path_resources_created", double(metrics.skia_path_resources_created));
    result.insert("path_resources_updated", double(metrics.skia_path_resources_updated));
    result.insert("interactive_readbacks", double(metrics.interactive_readbacks));
    result.insert("retained_cache_bytes", double(metrics.retained_cache_bytes));
    result.insert("skia_resources", resources.skia_resources);
    result.insert("skia_cache_bytes", double(resources.skia_cache_bytes));
    result.insert("skia_cache_limit", double(resources.skia_cache_limit));
    result.insert("app_texture_bytes", double(resources.app_texture_bytes));
    result.insert("active_generations", int(metrics.active_generations));
    result.insert("resize_commits", double(metrics.resize_commits));
    return result;
  };
  const auto geometry_values = [&] {
    std::array<GraphGeometryPtr, total_operations> values{};
    for (const auto& inspected : editor_.node_graphs.graph_evaluation().order) {
      const auto* value = inspected.value ? std::get_if<GraphGeometryPtr>(&*inspected.value) : nullptr;
      if (!value) continue;
      for (std::size_t branch = 0; branch < graphs.size(); ++branch) if (inspected.graph == graphs[branch])
        for (std::size_t op = 0; op < operations_per_branch; ++op) if (inspected.node == operation_ids[branch][op]) values[branch * operations_per_branch + op] = *value;
    }
    return values;
  };
  const auto exact_final = [&] {
    editor_.evaluation.request_evaluation_quality(EvaluationQuality::final);
    RectangleEvaluator reference; reference.set_quality(EvaluationQuality::final);
    (void)reference.evaluate_frame(editor_.session.document(), editor_.timeline.current_frame());
    const auto& actual = editor_.node_graphs.graph_evaluation().geometry; const auto& expected = reference.graph_evaluation().geometry;
    bool same = actual.size() == 8 && expected.size() == actual.size();
    for (const auto& [owner, geometry] : expected) {
      const auto found = actual.find(owner);
      if (found == actual.end() || !geometry || !found->second || geometry->members.size() != found->second->members.size()) { same = false; continue; }
      for (std::size_t i = 0; i < geometry->members.size(); ++i) {
        const auto& a = geometry->members[i]; const auto& b = found->second->members[i];
        same &= a.path && b.path && *a.path == *b.path && a.local_matrix == b.local_matrix &&
            a.index == b.index && a.count == b.count && a.filled_region == b.filled_region;
      }
    }
    check(same && reference.graph_evaluation().diagnostics.empty(), "exact fresh Final-quality convergence");
    editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive); return same;
  };
  const auto p95 = [](std::vector<double> values) {
    std::ranges::sort(values); return values.empty() ? 0. : values[std::size_t(std::ceil(values.size() * .95)) - 1];
  };
  const bool diagnostics = QCoreApplication::arguments().contains("--node-graph-modeling-diagnostics");
  const bool trace_events = diagnostics && QCoreApplication::arguments().contains("--motion-path-ui-events");
  if (trace_events) if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas"))
    view->viewport()->setObjectName("nodeGraphDiagnosticViewport");
  QJsonArray phases, warmup_observations, cache_observations, resource_observations;
  const auto changed_slots = [](const auto& before, const auto& after) {
    QJsonArray result;
    for (std::size_t i = 0; i < before.size(); ++i) if (before[i] != after[i]) result.append(int(i));
    return result;
  };
  const auto replay = [&](int repeat, bool scrub, int samples, bool record) {
    if (record) check(isActiveWindow(), "active timing reference window");
    check(editor_.timeline.set_animation_track_enabled(track_id, scrub).ok, "set replay track state");
    check(editor_.timeline.set_current_frame(239, true).ok, "replay start frame");
    if (!scrub) check(editor_.node_graphs.edit_graph_values({address}, 89.75).ok, "preview start value");
    editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive);
    timeline_->transport()->refresh(); canvas_->submit_scene(); pump_events();
    auto previous = geometry_values();
    check(std::ranges::all_of(previous, [](const auto& value) { return bool(value); }), "all operation results available");
    const auto before = record ? snapshot() : QJsonObject{};
    const auto source_paths = editor_.frame.metrics().source_path_evaluations;
    std::vector<double> graph_ms, evaluator_ms, frame_ms, command_ms, evaluation_wait_ms, events_ms, refresh_ms, render_ms, wait_ms, prepare_ms, display_ms, flush_ms, present_ms;
    for (auto* values : {&graph_ms, &evaluator_ms, &frame_ms, &command_ms, &evaluation_wait_ms, &events_ms, &refresh_ms, &render_ms, &wait_ms, &prepare_ms, &display_ms, &flush_ms, &present_ms}) values->reserve(samples);
    std::uint64_t hits{}, misses{}, compiles{}, unrelated{}, target_changes{};
    const bool capture_events = trace_events && record;
    MotionPathUiEventTrace event_trace;
    QJsonObject event_totals;
    std::size_t event_count{};
    if (capture_events) { event_trace.events.reserve(MotionPathUiEventTrace::capacity); event_trace.stages.reserve(MotionPathUiEventTrace::capacity); }
    if (!scrub) check(editor_.session.begin_transaction("Modeling parameter preview").ok, "preview begin");
    for (int i = 0; i < samples; ++i) {
      QElapsedTimer whole; whole.start();
      const auto generation = editor_.frame.metrics().scene_publications;
      check(scrub ? editor_.timeline.set_current_frame(i, true).ok : editor_.node_graphs.edit_graph_values({address}, 30. + i * .25).ok, "replay sample");
      command_ms.push_back(whole.nsecsElapsed() / 1e6);
      const auto& evaluation = editor_.node_graphs.graph_evaluation();
      const auto command_operations = evaluation.operations, command_hits = evaluation.cache_hits;
      // Opt-in diagnostics add observations to the frame path and cannot qualify timing.
      std::optional<decltype(previous)> commanded;
      if (diagnostics) commanded.emplace(geometry_values());
      // Interactive scrubs post work. Adopt that result before measuring its cache
      // counters and presenting it; the wait remains inside command-to-present.
      QElapsedTimer stage; stage.start(); (void)editor_.evaluation.evaluator();
      evaluation_wait_ms.push_back(stage.nsecsElapsed() / 1e6);
      graph_ms.push_back(evaluation.duration_ms); hits += evaluation.cache_hits; misses += evaluation.operations; compiles += evaluation.topology_compiles;
      const auto evaluated_operations = evaluation.operations, evaluated_hits = evaluation.cache_hits;
      const bool valid_outputs = evaluation.diagnostics.empty() && evaluation.geometry.size() == 8;
      const auto& metrics = editor_.frame.metrics();
      evaluator_ms.push_back(metrics.scene_publications != generation ? metrics.last_duration_ms : 0.);
      if (capture_events) { event_trace.events.clear(); event_trace.stages.clear(); MotionPathUiEventTrace::active = &event_trace; }
      stage.restart(); timeline_->transport()->refresh(); refresh_ms.push_back(stage.nsecsElapsed() / 1e6); MotionPathUiEventTrace::active = nullptr;
      QJsonObject sections; stage.restart(); canvas_->submit_scene(&sections); render_ms.push_back(stage.nsecsElapsed() / 1e6);
      wait_ms.push_back(sections.value("canvas_submit_present_wait").toDouble());
      const auto render = canvas_->metrics().last_render_stages;
      if (render.enabled) {
        prepare_ms.push_back(render.prepare_ms); display_ms.push_back(render.display_ms);
        flush_ms.push_back(render.flush_ms); present_ms.push_back(render.present_ms);
      }
      if (capture_events) {
        MotionPathUiEventTrace::active = &event_trace;
      }
      stage.restart(); pump_events(); events_ms.push_back(stage.nsecsElapsed() / 1e6); frame_ms.push_back(whole.nsecsElapsed() / 1e6);
      if (capture_events) {
        MotionPathUiEventTrace::active = nullptr;
        event_count += event_trace.events.size();
        // Nested event and stage spans overlap; keep receiver depths separate.
        for (const auto& event : event_trace.events) {
          const auto receiver = QString("%1/%2/%3/depth-%4").arg(event.type)
              .arg(QString::fromUtf8(event.receiver_class), event.receiver_name).arg(event.depth);
          event_totals.insert(receiver, event_totals.value(receiver).toDouble() + (event.end_ns - event.begin_ns) / 1e6);
        }
        for (const auto& span : event_trace.stages) {
          const auto name = QStringLiteral("stage/") + QString::fromUtf8(span.name);
          event_totals.insert(name, event_totals.value(name).toDouble() + (span.end_ns - span.begin_ns) / 1e6);
        }
      }
      // Check immutable cache identities outside the timed command/presentation path.
      const auto current = geometry_values();
      const auto unrelated_before = unrelated;
      for (std::size_t op = 0; op < current.size(); ++op) if (current[op] != previous[op]) {
        if (op >= 2 && op < operations_per_branch) ++target_changes; else ++unrelated;
      }
      if (diagnostics && cache_observations.size() < 32 && (unrelated != unrelated_before ||
          command_operations != changed_operations || command_hits != total_operations - changed_operations ||
          evaluation.operations != changed_operations || evaluation.cache_hits != total_operations - changed_operations)) {
        cache_observations.append(QJsonObject{{"repeat", repeat}, {"scrub", scrub}, {"record", record}, {"sample", i},
            {"command_operations", double(command_operations)}, {"command_hits", double(command_hits)},
            {"evaluated_operations", double(evaluated_operations)}, {"evaluated_hits", double(evaluated_hits)},
            {"present_operations", double(evaluation.operations)}, {"present_hits", double(evaluation.cache_hits)},
            {"command_changed_slots", changed_slots(previous, *commanded)},
            {"present_changed_slots", changed_slots(*commanded, current)}});
      }
      if (diagnostics && resource_observations.size() < 160 && (i == 0 || i % 16 == 15 || i + 1 == samples))
        resource_observations.append(QJsonObject{{"repeat", repeat}, {"scrub", scrub}, {"record", record}, {"sample", i}, {"resources", snapshot()}});
      check(valid_outputs && evaluation.diagnostics.empty() && evaluation.geometry.size() == 8, "eight valid output branches");
      check(evaluated_operations == changed_operations && evaluated_hits == total_operations - changed_operations, "only Transform and its dependent modeling chain miss cache");
      previous = current;
    }
    const auto after_samples = record ? snapshot() : QJsonObject{};
    QElapsedTimer release; release.start();
    if (!scrub) check(editor_.session.commit_transaction().ok, "preview release");
    const double release_ms = release.nsecsElapsed() / 1e6;
    const bool converged = exact_final();
    pump_events();
    const auto after = record ? snapshot() : QJsonObject{};
    check(compiles == 0 && unrelated == 0 && target_changes == std::uint64_t(samples) * changed_operations, "incremental branch isolation");
    if (!record) {
      warmup_observations.append(QJsonObject{{"phase", scrub ? "keyed-scrub" : "preview-and-release"},
          {"operation_cache_hits", double(hits)}, {"operation_cache_misses", double(misses)},
          {"target_geometry_regenerations", double(target_changes)}, {"unrelated_geometry_regenerations", double(unrelated)}});
      return;
    }
    check(prepare_ms.size() == std::size_t(samples), "render stage timings enabled for every sample");
    check(p95(frame_ms) <= 1000. / 60., "60 Hz command-to-present budget");
    check(after.value("effect_surface_allocations") == before.value("effect_surface_allocations") &&
        after.value("evaluator_surface_allocations") == before.value("evaluator_surface_allocations"), "zero surface allocation churn");
    check(after.value("interactive_readbacks") == before.value("interactive_readbacks"), "zero interactive readbacks");
    if (capture_events) check(!event_trace.overflow && !event_trace.stage_overflow, "UI event attribution stays within its bounded capture");
    phases.append(QJsonObject{{"repeat", repeat}, {"phase", scrub ? "keyed-scrub" : "preview-and-release"}, {"samples", samples},
        {"ui_event_totals_ms", event_totals}, {"ui_events_captured", double(event_count)},
        {"ui_event_overflow", event_trace.overflow || event_trace.stage_overflow},
        {"event_pump_total_ms", std::accumulate(events_ms.begin(), events_ms.end(), 0.)},
        {"graph_p95_ms", p95(graph_ms)}, {"scene_evaluator_p95_ms", p95(evaluator_ms)}, {"command_to_present_p95_ms", p95(frame_ms)},
        {"command_p95_ms", p95(command_ms)}, {"evaluation_wait_p95_ms", p95(evaluation_wait_ms)}, {"event_pump_p95_ms", p95(events_ms)},
        {"ui_refresh_p95_ms", p95(refresh_ms)}, {"render_submit_p95_ms", p95(render_ms)}, {"present_slot_wait_p95_ms", p95(wait_ms)},
        {"render_prepare_p95_ms", p95(prepare_ms)}, {"render_display_p95_ms", p95(display_ms)}, {"flush_submit_p95_ms", p95(flush_ms)},
        {"queue_present_p95_ms", p95(present_ms)}, {"render_stages_enabled", !prepare_ms.empty()}, {"release_ms", release_ms},
        {"operation_cache_hits", double(hits)}, {"operation_cache_misses", double(misses)}, {"topology_compiles", double(compiles)},
        {"target_geometry_regenerations", double(target_changes)}, {"unrelated_geometry_regenerations", double(unrelated)},
        {"unrelated_operation_cache_misses", double(misses) - double(target_changes)}, {"final_quality_exact", converged},
        {"source_path_evaluations", double(editor_.frame.metrics().source_path_evaluations - source_paths)},
        {"resources_before", before}, {"resources_after_samples", after_samples}, {"resources_after", after}});
  };
  // A short diagnostic uses the same graph and measured frame path, but is
  // deliberately separate from the frozen qualification and its capture gates.
  if (QCoreApplication::arguments().contains("--node-graph-modeling-probe")) {
    replay(0, false, 8, false);
    replay(1, false, 24, true); replay(1, true, 24, true);
    if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas"))
      check(view->viewport()->grab().save(output + "/graph-viewport.png"), "diagnostic graph viewport capture");
    const auto values = geometry_values();
    const auto geometry_size = [](const GraphGeometryPtr& geometry) {
      std::size_t elements{};
      if (geometry) for (const auto& member : geometry->members)
        if (member.path) elements += member.path->elements.size();
      return QJsonObject{{"members", geometry ? int(geometry->members.size()) : 0}, {"elements", double(elements)}};
    };
    // Attribute history's authored-document storage without changing the
    // measured replay or retaining another snapshot during qualification.
    const double heap_before_copy = motion_path_process_resources().value("heap_in_use_bytes").toDouble(-1.);
    double document_copy_bytes = -1.;
    if (heap_before_copy >= 0.) {
      const auto authored_copy = editor_.session.document();
      document_copy_bytes = motion_path_process_resources().value("heap_in_use_bytes").toDouble() - heap_before_copy;
      check(authored_copy == editor_.session.document(), "diagnostic authored snapshot");
    }
    QJsonObject report{{"qualification", false}, {"packet", "NODE-002 Phase 5 Bend timing probe"},
        {"failures", QJsonArray::fromStringList(failures)}, {"phases", phases},
        {"cache_observations", cache_observations}, {"resource_observations", resource_observations},
        {"warmup_observations", warmup_observations}, {"platform", motion_path_platform_metadata(*this)},
        {"canvas_zoom_scale", zoom}, {"bend_source", geometry_size(values[13])},
         {"bend_output", geometry_size(values[15])}, {"document_copy_heap_bytes", document_copy_bytes}};
    if (diagnostics) if (auto* view = dynamic_cast<vecto::ui::windows::NodeGraphCanvas*>(findChild<QGraphicsView*>("nodeGraphCanvas")))
      report.insert("node_cards", vecto::ui::windows::NodeGraphCanvasCards::diagnostics(*view));
    playback.set_mode(previous_mode);
    QFile result(output + "/timing-probe.json");
    check(result.open(QIODevice::WriteOnly) && result.write(QJsonDocument(report).toJson()) > 0, "timing probe report");
    QApplication::exit(failures.empty() ? 0 : 1); return;
  }
  replay(0, false, 240, false); replay(0, true, 240, false);
  const auto warm_resources = snapshot();
  for (int repeat = 1; repeat <= 3; ++repeat) { replay(repeat, false, 240, true); replay(repeat, true, 240, true); }
  const auto final_resources = snapshot();
  // Fixed workload, warmed renderer and one bounded last-value graph cache.
  // Live allocator bytes (in use + mapped blocks) where the allocator reports them: private-byte deltas
  // swing ±20 MiB with glibc free-space retention while live bytes stay flat. A final private ceiling still bounds bloat.
  constexpr double private_growth_limit = 8. * 1024 * 1024, private_ceiling = 768. * 1024 * 1024;
  const auto live = [](const QJsonObject& r) { return r.contains("heap_in_use_bytes") ? r.value("heap_in_use_bytes").toDouble() + r.value("heap_mapped_bytes").toDouble() : r.value("private_bytes").toDouble(); };
  const double private_growth = final_resources.value("private_bytes").toDouble() - warm_resources.value("private_bytes").toDouble(), live_growth = live(final_resources) - live(warm_resources);
  check(warm_resources.value("private_bytes").toDouble() >= 0 && live_growth <= private_growth_limit, "bounded warmed live memory (8 MiB)");
  check(final_resources.value("private_bytes").toDouble() <= private_ceiling, "bounded final private memory (768 MiB)");
  check(final_resources.value("retained_cache_bytes") == warm_resources.value("retained_cache_bytes") &&
      final_resources.value("skia_cache_bytes").toDouble() <= final_resources.value("skia_cache_limit").toDouble() &&
      // Textures the app owns outside Ganesh's budget are bounded by their own caches: no growth.
      final_resources.value("app_texture_bytes").toDouble() <= warm_resources.value("app_texture_bytes").toDouble() &&
      final_resources.value("active_generations") == warm_resources.value("active_generations"), "bounded renderer caches and generations");
  // Attribute retained heap growth separately, after all timing/resource gates.
  // Occupancy snapshots here must never become part of the measured frame path.
  const auto heap_bytes = [] { return motion_path_process_resources().value("heap_in_use_bytes").toDouble(-1.); };
  QJsonObject memory_probe{{"available", heap_bytes() >= 0}, {"measurement", "Untimed net heap occupancy deltas; not allocation-event counts"}};
  if (memory_probe.value("available").toBool()) {
    double command{}, refresh_bytes{}, submit{}, events{};
    const auto undo_before = editor_.session.undo_size();
    for (int i = 0; i < 32; ++i) {
      const double before = heap_bytes();
      check(editor_.timeline.set_current_frame(i, true).ok, "memory probe keyed frame");
      const double evaluated = heap_bytes();
      timeline_->transport()->refresh(); const double refreshed = heap_bytes();
      canvas_->submit_scene(); const double submitted = heap_bytes();
      pump_events(); const double settled = heap_bytes();
      command += evaluated - before; refresh_bytes += refreshed - evaluated;
      submit += submitted - refreshed; events += settled - submitted;
    }
    memory_probe.insert("frames", 32); memory_probe.insert("command_delta_bytes", command);
    memory_probe.insert("ui_refresh_delta_bytes", refresh_bytes); memory_probe.insert("render_submit_delta_bytes", submit);
    memory_probe.insert("event_delivery_delta_bytes", events);
    memory_probe.insert("undo_entries_added", double(editor_.session.undo_size() - undo_before));
    check(editor_.timeline.set_current_frame(239, true).ok, "restore capture frame after memory probe");
    timeline_->transport()->refresh(); canvas_->submit_scene(); pump_events();
  }
  const auto before_layout = geometry_values(); const auto publications = editor_.frame.metrics().scene_publications;
  const auto path_evaluations = editor_.frame.metrics().source_path_evaluations;
  auto graph = *node_graph(editor_.session.document(), graphs.front()); graph.nodes.front().position.x += 20;
  check(editor_.node_graphs.replace_node_graph(graphs.front(), graph, true).ok, "layout move");
  const bool layout_stable = editor_.frame.metrics().scene_publications == publications &&
      editor_.frame.metrics().source_path_evaluations == path_evaluations && before_layout == geometry_values();
  check(layout_stable, "layout causes zero geometry regeneration");
  const auto capture = [&](const char* name) {
    sync_panels(); canvas_->submit_scene(); wait(200);
    check(isActiveWindow() && windowHandle()->isExposed(), "active and exposed native capture window");
    check(externally_composed_native_widget(*this).save(output + "/" + name), "native graph and result capture");
  };
  capture("workload-overview.png");
  canvas_->frame_selected(1.5);
  const double capture_zoom = canvas_->zoom_scale();
  capture("animated.png");
  check(editor_.timeline.set_animation_track_enabled(track_id, false).ok && editor_.node_graphs.edit_graph_values({address}, 60.).ok, "acceptance base value");
  graph = *node_graph(editor_.session.document(), graphs.front());
  const auto save_example = [&](const NodeGraphTag& example, const char* name) {
    auto small = Document::make_new(); const auto owner = small.create_rectangle();
    check(small.replace_node_graphs(owner, {example}) && DocumentCodec::write_atomic(path(name), small).ok, "small acceptance example");
  };
  save_example(graph, "expand-stroke.vecto"); capture("expand-stroke.png");
  auto combined = graph;
  check(configure_graph_native(combined.nodes[3], "combine_geometry"), "Combine example defaults");
  combined.nodes[3].inputs[0] = combined.nodes[0].id; combined.nodes[3].inputs[1] = combined.nodes[2].id;
  check(editor_.node_graphs.replace_node_graph(graphs.front(), combined).ok, "Combine example");
  check(editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.size() == 2 * 256, "Combine retains both ordered members in each clone");
  save_example(combined, "combine.vecto"); capture("combine.png");
  auto diagnostic = graph; diagnostic.nodes[4].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "missing input diagnostic");
  save_example(diagnostic, "diagnostic.vecto"); capture("diagnostic.png");
  check(editor_.node_graphs.replace_node_graph(graphs.front(), graph).ok, "restore qualified graph");
  const AnimationPropertyAddress stroke_width{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, operation_ids.front()[4], "stroke_width")};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({stroke_width}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({stroke_width}, 12.).ok && editor_.timeline.set_current_frame(119).ok,
      "animated Expand Stroke acceptance example");
  check(DocumentCodec::write_atomic(path("expand-stroke-animated.vecto"), editor_.session.document()).ok, "save animated stroke example");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->centerOn(1140, 180); }
  capture("expand-stroke-animated.png");
  auto offset_graph = graph;
  offset_graph.nodes.resize(7);
  offset_graph.nodes[3].inputs[0] = offset_graph.nodes[0].id;
  auto offset = make("path_offset", {1140, 0}); offset.inputs[0] = offset_graph.nodes[3].id;
  offset_graph.nodes[4] = offset; offset_graph.nodes[5].inputs[0] = offset.id;
  check(editor_.node_graphs.replace_node_graph(graphs.front(), offset_graph).ok, "Path Offset acceptance example");
  check(editor_.node_graphs.graph_evaluation().diagnostics.empty() && editor_.node_graphs.graph_evaluation().geometry.contains(graphs.front().owner.text()),
      "Path Offset publishes explicit contour input");
  save_example(offset_graph, "path-offset.vecto"); capture("path-offset.png");
  const AnimationPropertyAddress offset_distance{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, offset.id, kGenerateDistance)};
  const AnimationPropertyAddress offset_join{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, offset.id, kGenerateLineJoin)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({offset_distance, offset_join}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({offset_distance}, -12.).ok &&
      editor_.node_graphs.edit_graph_values({offset_join}, std::string{"miter"}).ok && editor_.timeline.set_current_frame(180).ok,
      "animated signed offset and Step join acceptance example");
  check(DocumentCodec::write_atomic(path("path-offset-animated.vecto"), editor_.session.document()).ok, "save animated offset example");
  capture("path-offset-animated.png");
  const auto offset_track = editor_.session.document().find_base_animation_track(offset_distance.owner, offset_distance.property);
  check(offset_track && editor_.timeline.set_animation_track_enabled(offset_track->id, false).ok, "offset disabled track example");
  capture("path-offset-disabled.png");
  offset_graph.nodes[4].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), offset_graph).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Path Offset missing-input diagnostic");
  save_example(offset_graph, "path-offset-diagnostic.vecto"); capture("path-offset-diagnostic.png");
  check(editor_.node_graphs.replace_node_graph(graphs.front(), graph).ok, "restore Trim qualification chain");
  const AnimationPropertyAddress trim_end{graphs.front().owner, graph_parameter_property(graphs.front().tag, operation_ids.front()[5], kTrimEnd)};
  const auto profile_name = graph_parameter_property(graphs.front().tag, operation_ids.front()[5], "trim-length");
  const auto* profile = node_profile(editor_.session.document(), graphs.front().owner, profile_name);
  const AnimationPropertyAddress length_value{graphs.front().owner, node_profile_property(profile_name, profile->front().id, "value")};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({trim_end, length_value}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({trim_end}, .6).ok, "Trim range and profile keys");
  auto length = *node_profile(editor_.session.displayed_document(), graphs.front().owner, profile_name); length.front().value = .5;
  check(editor_.node_graphs.set_graph_profiles({{graphs.front().owner, profile_name}}, length).ok && editor_.timeline.set_current_frame(119).ok, "Trim profile active-track sample");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->scale(.6, .6); view->centerOn(1300, 550); }
  check(DocumentCodec::write_atomic(path("trim-curve-animated.vecto"), editor_.session.document()).ok, "save animated Trim example"); capture("trim-curve-animated.png");
  const auto length_track = editor_.session.document().find_base_animation_track(length_value.owner, length_value.property)->id;
  check(editor_.timeline.set_animation_track_enabled(length_track, false).ok, "Trim profile disabled track"); capture("trim-curve-disabled.png");
  auto trim_diagnostic = *node_graph(editor_.session.document(), graphs.front()); trim_diagnostic.nodes[6].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), trim_diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Trim missing source diagnostic");
  capture("trim-curve-diagnostic.png");
  auto rounding_graph = graph; rounding_graph.nodes.resize(7);
  rounding_graph.nodes[3].inputs[0] = rounding_graph.nodes[0].id;
  auto rounding = make("rounding", {1140, 0}); rounding.inputs[0] = graph.nodes[3].id;
  rounding_graph.nodes[4] = rounding; rounding_graph.nodes[5].inputs[0] = rounding.id;
  check(editor_.node_graphs.replace_node_graph(graphs.front(), rounding_graph).ok, "Rounding acceptance graph");
  const AnimationPropertyAddress radius{graphs.front().owner, graph_parameter_property(graphs.front().tag, rounding.id, kRoundingRadius)};
  const AnimationPropertyAddress shared_limit{graphs.front().owner, graph_parameter_property(graphs.front().tag, rounding.id, kRoundingSharedLimit)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({radius, shared_limit}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({radius}, 30.).ok &&
      editor_.node_graphs.edit_graph_values({shared_limit}, false).ok && editor_.timeline.set_current_frame(180).ok, "Rounding animated radius and Step limit");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->centerOn(1180, 180); }
  check(DocumentCodec::write_atomic(path("rounding-animated.vecto"), editor_.session.document()).ok, "save animated Rounding"); capture("rounding-animated.png");
  const auto radius_track = editor_.session.document().find_base_animation_track(radius.owner, radius.property)->id;
  check(editor_.timeline.set_animation_track_enabled(radius_track, false).ok, "Rounding disabled radius"); capture("rounding-disabled.png");
  rounding_graph.nodes[4].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), rounding_graph).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Rounding missing input");
  capture("rounding-diagnostic.png");
  check(editor_.node_graphs.replace_node_graph(graphs.front(), graph).ok, "restore Resampler chain");
  const AnimationPropertyAddress spacing{graphs.front().owner, graph_parameter_property(graphs.front().tag, operation_ids.front()[6], kResampleSpacing)};
  const AnimationPropertyAddress resample_mode{graphs.front().owner, graph_parameter_property(graphs.front().tag, operation_ids.front()[6], kResampleMode)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({spacing, resample_mode}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({spacing}, 20.).ok &&
      editor_.node_graphs.edit_graph_values({resample_mode}, std::string{"smooth-uniform"}).ok, "Resampler spacing and Step mode keys");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->centerOn(1960, 180); }
  check(DocumentCodec::write_atomic(path("resampler-animated.vecto"), editor_.session.document()).ok, "save animated Resampler"); capture("resampler-animated.png");
  const auto spacing_track = editor_.session.document().find_base_animation_track(spacing.owner, spacing.property)->id;
  check(editor_.timeline.set_animation_track_enabled(spacing_track, false).ok, "Resampler disabled spacing"); capture("resampler-disabled.png");
  auto resample_diagnostic = *node_graph(editor_.session.document(), graphs.front()); resample_diagnostic.nodes[7].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), resample_diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Resampler missing input");
  capture("resampler-diagnostic.png");
  check(editor_.node_graphs.replace_node_graph(graphs.front(), graph).ok, "restore Subdivide chain");
  const AnimationPropertyAddress divisions{graphs.front().owner, graph_parameter_property(graphs.front().tag, operation_ids.front()[7], kSubdivideDivisions)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({divisions}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({divisions}, std::int64_t{6}).ok, "Subdivide count keys");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->centerOn(2320, 150); }
  check(DocumentCodec::write_atomic(path("subdivide-animated.vecto"), editor_.session.document()).ok, "save animated Subdivide"); capture("subdivide-animated.png");
  check(editor_.timeline.set_animation_track_enabled(editor_.session.document().find_base_animation_track(divisions.owner, divisions.property)->id, false).ok,
      "Subdivide disabled count"); capture("subdivide-disabled.png");
  auto subdivide_diagnostic = *node_graph(editor_.session.document(), graphs.front()); subdivide_diagnostic.nodes[8].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), subdivide_diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Subdivide missing input");
  capture("subdivide-diagnostic.png");
  // A downstream partial Trim makes traversal direction visible; the unchanged
  // filled outline in the cumulative stress fixture alone cannot demonstrate it.
  auto reverse_example = graph; reverse_example.nodes.clear();
  auto reverse_source = make("rectangle", {0, 0});
  set(reverse_source, kPrimitiveWidth, 200.); set(reverse_source, kPrimitiveHeight, 100.);
  auto reverse = make("reverse_curve", {380, 0}); reverse.inputs[0] = reverse_source.id;
  auto reverse_trim = make("trim_curve", {760, 0}); reverse_trim.inputs[0] = reverse.id; set(reverse_trim, kTrimEnd, .35);
  auto reverse_output = graph.nodes[5]; reverse_output.position = {1140, 0}; reverse_output.inputs[0] = reverse_trim.id;
  reverse_example.nodes = {reverse_source, reverse, reverse_trim, reverse_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), reverse_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Reverse Curve acceptance example");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->centerOn(650, 100); }
  save_example(reverse_example, "reverse-curve.vecto"); capture("reverse-curve.png");
  auto double_reverse = reverse_example; auto again = make("reverse_curve", {760, 0}); again.inputs[0] = reverse.id;
  double_reverse.nodes[2].inputs[0] = again.id; double_reverse.nodes[2].position.x = 1140;
  double_reverse.nodes[3].position.x = 1520; double_reverse.nodes.push_back(again);
  check(editor_.node_graphs.replace_node_graph(graphs.front(), double_reverse).ok, "double Reverse Curve example");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->scale(.8, .8); view->centerOn(880, 100); }
  save_example(double_reverse, "reverse-curve-twice.vecto"); capture("reverse-curve-twice.png");
  check(editor_.node_graphs.replace_node_graph(graphs.front(), reverse_example).ok, "restore single Reverse Curve");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->centerOn(650, 100); }
  const AnimationPropertyAddress reverse_width{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, reverse_source.id, kPrimitiveWidth)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({reverse_width}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({reverse_width}, 320.).ok && editor_.timeline.set_current_frame(119).ok,
      "Reverse Curve upstream animation");
  check(DocumentCodec::write_atomic(path("reverse-curve-animated.vecto"), editor_.session.document()).ok, "save animated Reverse Curve"); capture("reverse-curve-animated.png");
  check(editor_.timeline.set_animation_track_enabled(editor_.session.document().find_base_animation_track(reverse_width.owner, reverse_width.property)->id, false).ok,
      "Reverse Curve upstream disabled track"); capture("reverse-curve-disabled.png");
  auto reverse_diagnostic = *node_graph(editor_.session.document(), graphs.front()); reverse_diagnostic.nodes[1].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), reverse_diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Reverse Curve missing input");
  save_example(reverse_diagnostic, "reverse-curve-diagnostic.vecto"); capture("reverse-curve-diagnostic.png");
  // A visible gap between two explicit members demonstrates collective welding;
  // the output retains both members while their nearby anchors share centroids.
  auto weld_example = graph; weld_example.nodes.clear();
  auto weld_source = make("rectangle", {0, 0});
  set(weld_source, kPrimitiveWidth, 100.); set(weld_source, kPrimitiveHeight, 100.);
  auto weld_move = make(kGraphTransform, {380, 300}); weld_move.inputs[0] = weld_source.id;
  set(weld_move, kGraphTransformPositionX, 106.);
  auto weld_combine = make("combine_geometry", {760, 0}); weld_combine.inputs[0] = weld_source.id; weld_combine.inputs[1] = weld_move.id;
  auto weld = make("weld", {1140, 0}); weld.inputs[0] = weld_combine.id;
  auto weld_output = graph.nodes[5]; weld_output.position = {1520, 0}; weld_output.inputs[0] = weld.id;
  weld_example.nodes = {weld_source, weld_move, weld_combine, weld, weld_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), weld_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Weld acceptance example");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->scale(.8, .8); view->centerOn(920, 120); }
  save_example(weld_example, "weld.vecto"); capture("weld.png");
  const AnimationPropertyAddress weld_distance{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, weld.id, kWeldDistance)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({weld_distance}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({weld_distance}, 10.).ok && editor_.timeline.set_current_frame(180).ok,
      "Weld animated distance");
  check(editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.size() == 2, "Weld retains both aggregate source members");
  check(DocumentCodec::write_atomic(path("weld-animated.vecto"), editor_.session.document()).ok, "save animated Weld"); capture("weld-animated.png");
  check(editor_.timeline.set_animation_track_enabled(editor_.session.document().find_base_animation_track(weld_distance.owner, weld_distance.property)->id, false).ok,
      "Weld disabled distance track"); capture("weld-disabled.png");
  auto weld_diagnostic = *node_graph(editor_.session.document(), graphs.front()); weld_diagnostic.nodes[3].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), weld_diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Weld missing input");
  save_example(weld_diagnostic, "weld-diagnostic.vecto"); capture("weld-diagnostic.png");
  // Two trimmed edges expose Bridge's cross-member join. Expand Stroke makes
  // the open centerline and signed curvature visible without changing intent.
  auto bridge_example = graph; bridge_example.nodes.clear();
  auto bridge_source = make("rectangle", {0, 0});
  set(bridge_source, kPrimitiveWidth, 100.); set(bridge_source, kPrimitiveHeight, 100.);
  auto bridge_trim = make("trim_curve", {380, 0}); bridge_trim.inputs[0] = bridge_source.id;
  set(bridge_trim, kTrimStart, .75); set(bridge_trim, kTrimEnd, 1.);
  auto bridge_move = make(kGraphTransform, {760, 300}); bridge_move.inputs[0] = bridge_trim.id; set(bridge_move, kGraphTransformPositionX, 160.);
  auto bridge_combine = make("combine_geometry", {1140, 0}); bridge_combine.inputs[0] = bridge_trim.id; bridge_combine.inputs[1] = bridge_move.id;
  auto bridge = make("bridge", {1520, 0}); bridge.inputs[0] = bridge_combine.id;
  set(bridge, kBridgeMaximumDistance, 40.); set(bridge, kBridgeCurvature, -.75);
  auto bridge_stroke = make("expand_stroke", {1900, 0}); bridge_stroke.inputs[0] = bridge.id; set(bridge_stroke, "stroke_width", 6.);
  auto bridge_output = graph.nodes[5]; bridge_output.position = {2280, 0}; bridge_output.inputs[0] = bridge_stroke.id;
  bridge_example.nodes = {bridge_source, bridge_trim, bridge_move, bridge_combine, bridge, bridge_stroke, bridge_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), bridge_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty() &&
      editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.size() == 2, "Bridge separated centerline acceptance example");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->scale(.8, .8); view->centerOn(1500, 120); }
  save_example(bridge_example, "bridge.vecto"); capture("bridge.png");
  const AnimationPropertyAddress bridge_distance{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, bridge.id, kBridgeMaximumDistance)};
  const AnimationPropertyAddress bridge_curvature{graphs.front().owner,
      graph_parameter_property(graphs.front().tag, bridge.id, kBridgeCurvature)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({bridge_distance, bridge_curvature}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({bridge_distance}, 100.).ok &&
      editor_.node_graphs.edit_graph_values({bridge_curvature}, .75).ok && editor_.timeline.set_current_frame(180).ok,
      "Bridge animated maximum distance and signed curvature");
  check(editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.size() == 1, "Bridge joins both open members");
  check(DocumentCodec::write_atomic(path("bridge-animated.vecto"), editor_.session.document()).ok, "save animated Bridge"); capture("bridge-animated.png");
  for (const auto& property : {bridge_distance, bridge_curvature}) check(editor_.timeline.set_animation_track_enabled(
      editor_.session.document().find_base_animation_track(property.owner, property.property)->id, false).ok, "Bridge disabled parameter track");
  check(editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.size() == 2, "Bridge disabled distance restores separated members");
  capture("bridge-disabled.png");
  auto bridge_diagnostic = *node_graph(editor_.session.document(), graphs.front()); bridge_diagnostic.nodes[4].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), bridge_diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Bridge missing input");
  save_example(bridge_diagnostic, "bridge-diagnostic.vecto"); capture("bridge-diagnostic.png");
  // A trimmed corner exposes same-contour closure and the Smooth Step switch.
  auto close_example = graph; close_example.nodes.clear();
  auto close_source = make("rectangle", {0, 0}); set(close_source, kPrimitiveWidth, 160.); set(close_source, kPrimitiveHeight, 120.);
  auto close_trim = make("trim_curve", {380, 0}); close_trim.inputs[0] = close_source.id;
  set(close_trim, kTrimStart, .075); set(close_trim, kTrimEnd, .925);
  auto close = make("close_gaps", {760, 0}); close.inputs[0] = close_trim.id; set(close, kCloseGapsDistance, 40.);
  auto close_stroke = make("expand_stroke", {1140, 0}); close_stroke.inputs[0] = close.id; set(close_stroke, "stroke_width", 6.);
  auto close_output = graph.nodes[5]; close_output.position = {1520, 0}; close_output.inputs[0] = close_stroke.id;
  close_example.nodes = {close_source, close_trim, close, close_stroke, close_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), close_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Close Gaps open corner acceptance example");
  const auto close_base = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->scale(.8, .8); view->centerOn(800, 120); }
  save_example(close_example, "close-gaps.vecto"); capture("close-gaps.png");
  const AnimationPropertyAddress close_distance{graphs.front().owner, graph_parameter_property(graphs.front().tag, close.id, kCloseGapsDistance)};
  const AnimationPropertyAddress close_smooth{graphs.front().owner, graph_parameter_property(graphs.front().tag, close.id, kCloseGapsSmooth)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({close_distance, close_smooth}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(120).ok && editor_.node_graphs.edit_graph_values({close_smooth}, true).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({close_distance}, 100.).ok && editor_.timeline.set_current_frame(180).ok,
      "Close Gaps animated distance and Step Smooth");
  check(*editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.front().path != *close_base->members.front().path &&
      animation_base_value(editor_.session.displayed_document(), close_smooth.owner, close_smooth.property) == AnimationValue{true}, "Close Gaps closes the corner with a smooth connector");
  check(DocumentCodec::write_atomic(path("close-gaps-animated.vecto"), editor_.session.document()).ok, "save animated Close Gaps"); capture("close-gaps-animated.png");
  for (const auto& property : {close_distance, close_smooth}) check(editor_.timeline.set_animation_track_enabled(
      editor_.session.document().find_base_animation_track(property.owner, property.property)->id, false).ok, "Close Gaps disabled parameter track");
  check(*editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.front().path == *close_base->members.front().path,
      "Close Gaps disabled distance restores open corner"); capture("close-gaps-disabled.png");
  auto close_diagnostic = *node_graph(editor_.session.document(), graphs.front()); close_diagnostic.nodes[2].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), close_diagnostic).ok && !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Close Gaps missing input");
  save_example(close_diagnostic, "close-gaps-diagnostic.vecto"); capture("close-gaps-diagnostic.png");
  // Isolate the small example only after all eight-branch timing/resource checks.
  for (std::size_t i = 1; i < graphs.size(); ++i)
    check(editor_.session.select(graphs[i].owner, SelectionGesture::replace).ok && editor_.hierarchy.set_selection_visibility(Visibility::off).ok,
        "hide other stress owners for Cloner captures");
  check(editor_.session.select(graphs.front().owner, SelectionGesture::replace).ok, "select Cloner capture owner");
  auto cloner_example = graph; cloner_example.nodes.clear();
  auto clone_source = make("rectangle", {0, 0}); set(clone_source, kPrimitiveWidth, 40.); set(clone_source, kPrimitiveHeight, 20.);
  auto clone_member = make(kGraphTransform, {380, 300}); clone_member.inputs[0] = clone_source.id; set(clone_member, kGraphTransformPositionX, 60.);
  auto clone_group = make("combine_geometry", {760, 0}); clone_group.inputs[0] = clone_source.id; clone_group.inputs[1] = clone_member.id;
  auto cloner = make("cloner", {1140, 0}); cloner.inputs[0] = clone_group.id;
  set(cloner, kClonerDistribution, std::int64_t{1}); set(cloner, kClonerRadialRadius, 140.);
  auto clone_after = make(kGraphTransform, {1520, 0}); clone_after.inputs[0] = cloner.id; set(clone_after, kGraphTransformRotation, 15.); set(clone_after, kGraphTransformPivotMode, std::string{"fixed"});
  auto clone_output = graph.nodes[5]; clone_output.position = {1900, 0}; clone_output.inputs[0] = clone_after.id;
  cloner_example.nodes = {clone_source, clone_member, clone_group, cloner, clone_after, clone_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), cloner_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Cloner grouped construction acceptance example");
  const auto clone_base = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  check(clone_base->members.size() == 16 && std::ranges::all_of(clone_base->members, [&](const auto& member) { return member.path == clone_base->members.front().path; }),
      "Cloner shares grouped source paths through downstream transform");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->scale(.65, .65); view->centerOn(1100, 230); }
  canvas_->frame_selected(.7); save_example(cloner_example, "cloner.vecto"); capture("cloner.png");
  const AnimationPropertyAddress clone_phase{graphs.front().owner, graph_parameter_property(graphs.front().tag, cloner.id, kClonerRadialPhase)};
  const AnimationPropertyAddress clone_count{graphs.front().owner, graph_parameter_property(graphs.front().tag, cloner.id, kClonerRadialCount)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({clone_phase, clone_count}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(120).ok && editor_.node_graphs.edit_graph_values({clone_count}, std::int64_t{12}).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({clone_phase}, 60.).ok && editor_.timeline.set_current_frame(180).ok,
      "Cloner animated phase and Step population");
  check(editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.size() == 24, "Cloner animated grouped count");
  check(DocumentCodec::write_atomic(path("cloner-animated.vecto"), editor_.session.document()).ok, "save animated Cloner"); capture("cloner-animated.png");
  for (const auto& property : {clone_phase, clone_count}) check(editor_.timeline.set_animation_track_enabled(
      editor_.session.document().find_base_animation_track(property.owner, property.property)->id, false).ok, "Cloner disabled parameter track");
  check(editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.size() == 16, "Cloner disabled count restores grouped base population");
  check(DocumentCodec::write_atomic(path("cloner-disabled.vecto"), editor_.session.document()).ok, "save disabled Cloner"); capture("cloner-disabled.png");
  auto clone_diagnostic = *node_graph(editor_.session.document(), graphs.front()); clone_diagnostic.nodes[3].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), clone_diagnostic).ok && !editor_.node_graphs.graph_evaluation().geometry.contains(graphs.front().owner.text()) &&
      !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Cloner missing Source clears output");
  save_example(clone_diagnostic, "cloner-diagnostic.vecto"); capture("cloner-diagnostic.png");
  auto symmetry_example = graph; symmetry_example.nodes.clear();
  auto symmetry_source = make("rectangle", {0, 0}); set(symmetry_source, kPrimitiveWidth, 80.); set(symmetry_source, kPrimitiveHeight, 30.);
  auto symmetry_member = make(kGraphTransform, {380, 0}); symmetry_member.inputs[0] = symmetry_source.id;
  set(symmetry_member, kGraphTransformPositionX, 70.); set(symmetry_member, kGraphTransformPositionY, 40.);
  auto symmetry = make("symmetry", {760, 0}); symmetry.inputs[0] = symmetry_member.id; set(symmetry, kSymmetryAxes, std::int64_t{3});
  auto symmetry_after = make(kGraphTransform, {1140, 0}); symmetry_after.inputs[0] = symmetry.id; set(symmetry_after, kGraphTransformRotation, 15.); set(symmetry_after, kGraphTransformPivotMode, std::string{"fixed"});
  auto symmetry_output = graph.nodes[5]; symmetry_output.position = {1520, 0}; symmetry_output.inputs[0] = symmetry_after.id;
  symmetry_example.nodes = {symmetry_source, symmetry_member, symmetry, symmetry_after, symmetry_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), symmetry_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Symmetry explicit Source acceptance example");
  const auto symmetry_base = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  check(symmetry_base->members.size() == 1 && std::ranges::count(symmetry_base->members.front().path->elements, PathVerb::move, &PathElement::verb) == 6,
      "Symmetry native alternating three-axis construction feeds downstream transform");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->scale(.7, .7); view->centerOn(900, 200); }
  canvas_->frame_selected(1.); save_example(symmetry_example, "symmetry.vecto"); capture("symmetry.png");
  const auto symmetry_address = [&](std::string_view property) {
    return AnimationPropertyAddress{graphs.front().owner, graph_parameter_property(graphs.front().tag, symmetry.id, property)};
  };
  const auto symmetry_angle = symmetry_address(kSymmetryAngle), symmetry_axes = symmetry_address(kSymmetryAxes);
  const auto symmetry_pattern = symmetry_address(kSymmetryPattern), symmetry_trim = symmetry_address(kSymmetryTrimOverlap);
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({symmetry_angle, symmetry_axes, symmetry_pattern, symmetry_trim}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(120).ok && editor_.node_graphs.edit_graph_values({symmetry_axes}, std::int64_t{5}).ok &&
      editor_.node_graphs.edit_graph_values({symmetry_pattern}, std::string{"repeat"}).ok && editor_.node_graphs.edit_graph_values({symmetry_trim}, true).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({symmetry_angle}, 30.).ok && editor_.timeline.set_current_frame(180).ok,
      "Symmetry animated angle, Step axes/pattern and sector trim");
  const auto symmetry_animated = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  check(symmetry_animated->members.size() == 1 && std::ranges::count(symmetry_animated->members.front().path->elements, PathVerb::move, &PathElement::verb) == 10 &&
      *symmetry_animated->members.front().path != *symmetry_base->members.front().path, "Symmetry animated native sector-clipped ten-copy result");
  check(DocumentCodec::write_atomic(path("symmetry-animated.vecto"), editor_.session.document()).ok, "save animated Symmetry"); capture("symmetry-animated.png");
  for (const auto& property : {symmetry_angle, symmetry_axes, symmetry_pattern, symmetry_trim}) check(editor_.timeline.set_animation_track_enabled(
      editor_.session.document().find_base_animation_track(property.owner, property.property)->id, false).ok, "Symmetry disabled parameter track");
  check(*editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.front().path == *symmetry_base->members.front().path,
      "Symmetry disabled tracks restore native base geometry");
  check(DocumentCodec::write_atomic(path("symmetry-disabled.vecto"), editor_.session.document()).ok, "save disabled Symmetry"); capture("symmetry-disabled.png");
  auto symmetry_diagnostic = *node_graph(editor_.session.document(), graphs.front()); symmetry_diagnostic.nodes[2].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), symmetry_diagnostic).ok && !editor_.node_graphs.graph_evaluation().geometry.contains(graphs.front().owner.text()) &&
      !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Symmetry missing Source clears output");
  save_example(symmetry_diagnostic, "symmetry-diagnostic.vecto"); capture("symmetry-diagnostic.png");
  auto blend_example = graph; blend_example.nodes.clear();
  auto blend_a = make("rectangle", {0, 0}); set(blend_a, kPrimitiveWidth, 40.); set(blend_a, kPrimitiveHeight, 100.);
  auto blend_b = make("circle", {0, 340}); set(blend_b, kPrimitiveWidth, 70.); set(blend_b, kPrimitiveHeight, 70.);
  auto blend_member = make(kGraphTransform, {380, 340}); blend_member.inputs[0] = blend_b.id;
  set(blend_member, kGraphTransformPositionX, 320.); set(blend_member, kGraphTransformPositionY, 70.);
  auto blend = make("blend_geometry", {760, 0}); blend.inputs[0] = blend_a.id; blend.inputs[1] = blend_member.id;
  auto blend_after = make(kGraphTransform, {1140, 0}); blend_after.inputs[0] = blend.id; set(blend_after, kGraphTransformRotation, -10.); set(blend_after, kGraphTransformPivotMode, std::string{"fixed"});
  auto blend_output = graph.nodes[5]; blend_output.position = {1520, 0}; blend_output.inputs[0] = blend_after.id;
  blend_example.nodes = {blend_a, blend_b, blend_member, blend, blend_after, blend_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), blend_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Blend Geometry explicit ordered source acceptance example");
  const auto blend_base = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  check(blend_base->members.size() == 5 && blend_base->members.front().index == 0 && blend_base->members.back().index == 4,
      "Blend native three intermediate steps and exact endpoint population feed downstream transform");
  if (auto* view = findChild<QGraphicsView*>("nodeGraphCanvas")) { view->resetTransform(); view->scale(.65, .65); view->centerOn(900, 250); }
  canvas_->frame_selected(.8); save_example(blend_example, "blend-geometry.vecto"); capture("blend-geometry.png");
  const auto blend_name = graph_parameter_property(graphs.front().tag, blend.id, "blend-shape");
  const AnimationPropertyAddress blend_steps{graphs.front().owner, graph_parameter_property(graphs.front().tag, blend.id, kBlendIntermediateCount)};
  const AnimationPropertyAddress blend_stack{graphs.front().owner, graph_parameter_property(graphs.front().tag, blend.id, kBlendReverseStacking)};
  const AnimationPropertyAddress blend_handle{graphs.front().owner, node_profile_property(blend_name, blend.shape_profile.front().id, "out.y")};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({blend_steps, blend_stack, blend_handle}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(120).ok && editor_.node_graphs.edit_graph_values({blend_steps}, std::int64_t{6}).ok && editor_.node_graphs.edit_graph_values({blend_stack}, true).ok &&
      editor_.timeline.set_current_frame(239).ok, "Blend animated Step count and front-to-back reversal");
  auto blend_profile = *node_profile(editor_.session.displayed_document(), graphs.front().owner, blend_name); blend_profile.front().out_handle.y = 0.;
  check(editor_.node_graphs.set_graph_profiles({{graphs.front().owner, blend_name}}, blend_profile).ok && editor_.timeline.set_current_frame(180).ok, "Blend animated stable Shape handle");
  const auto blend_animated = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  check(blend_animated->members.size() == 8 && blend_animated->members.front().index == 7 && blend_animated->members.back().index == 0 &&
      *blend_animated->members.front().path == *blend_base->members.back().path, "Blend animated Shape/count and reverse sample order preserve exact endpoint path");
  check(DocumentCodec::write_atomic(path("blend-geometry-animated.vecto"), editor_.session.document()).ok, "save animated Blend Geometry"); capture("blend-geometry-animated.png");
  for (const auto& property : {blend_steps, blend_stack, blend_handle}) check(editor_.timeline.set_animation_track_enabled(
      editor_.session.document().find_base_animation_track(property.owner, property.property)->id, false).ok, "Blend disabled parameter/profile track");
  const auto blend_disabled = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  check(blend_disabled->members.size() == 5 && blend_disabled->members.front().index == 0 &&
      *blend_disabled->members[1].path == *blend_base->members[1].path && blend_disabled->members[1].local_matrix == blend_base->members[1].local_matrix,
      "Blend disabled tracks restore native base Shape, count and transforms");
  check(DocumentCodec::write_atomic(path("blend-geometry-disabled.vecto"), editor_.session.document()).ok, "save disabled Blend Geometry"); capture("blend-geometry-disabled.png");
  auto blend_diagnostic = *node_graph(editor_.session.document(), graphs.front()); blend_diagnostic.nodes[3].inputs[1].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), blend_diagnostic).ok && !editor_.node_graphs.graph_evaluation().geometry.contains(graphs.front().owner.text()) &&
      !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Blend missing Source B clears output");
  save_example(blend_diagnostic, "blend-geometry-diagnostic.vecto"); capture("blend-geometry-diagnostic.png");
  auto bend_example = graph; bend_example.nodes.clear();
  auto bend_a = make("rectangle", {0, 0}); set(bend_a, kPrimitiveWidth, 200.); set(bend_a, kPrimitiveHeight, 100.);
  auto bend_b = make("rectangle", {0, 340}); set(bend_b, kPrimitiveWidth, 100.); set(bend_b, kPrimitiveHeight, 160.);
  auto bend_member = make(kGraphTransform, {380, 340}); bend_member.inputs[0] = bend_b.id; set(bend_member, kGraphTransformPositionX, 60.);
  auto bend_boolean = make("boolean_geometry", {760, 0}); bend_boolean.inputs[0] = bend_a.id; bend_boolean.inputs[1] = bend_member.id;
  set(bend_boolean, kBooleanMode, std::string{"difference"});
  auto bend_stroke = make("expand_stroke", {1140, 0}); bend_stroke.inputs[0] = bend_boolean.id; set(bend_stroke, "stroke_width", 6.);
  auto bend = make("bend", {1520, 0}); bend.inputs[0] = bend_stroke.id; set(bend, kBendStrength, 70.);
  auto bend_output = graph.nodes[5]; bend_output.position = {1900, 0}; bend_output.inputs[0] = bend.id;
  bend_example.nodes = {bend_a, bend_b, bend_member, bend_boolean, bend_stroke, bend, bend_output};
  check(editor_.node_graphs.replace_node_graph(graphs.front(), bend_example).ok && editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Bend explicit Boolean and stroke source example");
  if (auto* frame = findChild<QPushButton*>("nodeGraphFrameAll")) frame->click();
  canvas_->frame_selected(1.5); save_example(bend_example, "bend.vecto"); capture("bend.png");
  const auto bend_base = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  const AnimationPropertyAddress bend_strength{graphs.front().owner, graph_parameter_property(graphs.front().tag, bend.id, kBendStrength)};
  const AnimationPropertyAddress bend_rotation{graphs.front().owner, graph_parameter_property(graphs.front().tag, bend.id, kTransformRotation)};
  const AnimationPropertyAddress bend_mode{graphs.front().owner, graph_parameter_property(graphs.front().tag, bend.id, kBendMode)};
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.component_animation_command({bend_strength, bend_rotation, bend_mode}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(239).ok && editor_.node_graphs.edit_graph_values({bend_strength}, -90.).ok && editor_.node_graphs.edit_graph_values({bend_rotation}, 25.).ok &&
      editor_.timeline.set_current_frame(120).ok && editor_.node_graphs.edit_graph_values({bend_mode}, std::string{"unlimited"}).ok && editor_.timeline.set_current_frame(180).ok,
      "Bend animated strength, local cage and discrete mode");
  check(*editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text())->members.front().path != *bend_base->members.front().path, "Bend animated deformation changes canonical curves");
  check(DocumentCodec::write_atomic(path("bend-animated.vecto"), editor_.session.document()).ok, "save animated Bend"); capture("bend-animated.png");
  for (const auto& property : {bend_strength, bend_rotation, bend_mode}) check(editor_.timeline.set_animation_track_enabled(
      editor_.session.document().find_base_animation_track(property.owner, property.property)->id, false).ok, "Bend disabled parameter track");
  const auto bend_disabled = editor_.node_graphs.graph_evaluation().geometry.at(graphs.front().owner.text());
  check(*bend_disabled->members.front().path == *bend_base->members.front().path && bend_disabled->members.front().local_matrix == bend_base->members.front().local_matrix,
      "Bend disabled tracks restore authored deformation and cage");
  check(DocumentCodec::write_atomic(path("bend-disabled.vecto"), editor_.session.document()).ok, "save disabled Bend"); capture("bend-disabled.png");
  auto bend_diagnostic = *node_graph(editor_.session.document(), graphs.front()); bend_diagnostic.nodes[5].inputs[0].reset();
  check(editor_.node_graphs.replace_node_graph(graphs.front(), bend_diagnostic).ok && !editor_.node_graphs.graph_evaluation().geometry.contains(graphs.front().owner.text()) &&
      !editor_.node_graphs.graph_evaluation().diagnostics.empty(), "Bend missing Source clears output");
  save_example(bend_diagnostic, "bend-diagnostic.vecto"); capture("bend-diagnostic.png");
  QFile fixture(output + "/workload.vecto"); QByteArray digest;
  if (check(fixture.open(QIODevice::ReadOnly), "fixture digest input")) digest = QCryptographicHash::hash(fixture.readAll(), QCryptographicHash::Sha256).toHex();
  QJsonObject report{{"passed", failures.empty()}, {"qualification", !diagnostics},
      {"cache_observations", cache_observations}, {"resource_observations", resource_observations},
      {"failures", QJsonArray::fromStringList(failures)}, {"packet", "NODE-002 Phase 5: Bend"},
      {"bend_workload", "Frozen Phase 4 Blend/Symmetry/radial Cloner(256,radius=300) chain, followed by Bend(strength=60deg,axis=vertical,mode=limited,width=600,height=600,start=0,end=1,cageX=-300,cageY=-300,rotation=0,scale=1,pivot=0). Owner-local frame composed into the native view/document accuracy contexts."},
      {"bend_example", "Rectangle A(200x100), Rectangle B(100x160) -> Transform(X=60) -> Boolean Difference -> Expand Stroke(width=6) -> Bend(strength=70,native horizontal Limited cage 320x240) -> Geometry Output. Strength keys (0,70),(239,-90), Cage Rotation (0,0),(239,25), Unlimited Step at 120; frame 180 captured. Disabled tracks restore authored deformation and cage."},
      {"bend_capture_camera", "Other seven stress owners remain hidden only after measurement; selected owner framed at maximum scale 1.5 and the complete graph framed with the production Frame All control."},
      {"blend_geometry_example", "Rectangle(40x100), Circle(radius=35) -> Transform(X=320,Y=70) -> Blend Geometry(steps=3) -> Transform(rotation=-10) -> Geometry Output. Step keys at 120 set steps=6 and reverse stacking; Shape first out.y keys (0,1/3),(239,0). Frame 180 has eight reverse-ordered samples with exact endpoints; disabled tracks restore five samples."},
      {"blend_geometry_capture_camera", "Other seven stress owners remain hidden only after measurement; selected owner framed at maximum scale 0.8."},
      {"symmetry_example", "Rectangle(80x30) -> Transform(X=70,Y=40) -> Symmetry(axes=3,alternating) -> Transform(rotation=15) -> Geometry Output. Angle keys (0,0), (239,30); Step keys at 120 change axes to 5, pattern to repeat and Trim Overlap to true. Frame 180 has ten sector-clipped copies; disabled tracks restore six alternating copies."},
      {"symmetry_capture_camera", "Other seven stress owners remain hidden only after measurement; selected owner framed at maximum scale 1."},
      {"cloner_example", "Rectangle(40x20) and same source translated X=60 -> Combine -> Cloner(radial,count=8,radius=140) -> Transform(rotation=15) -> Geometry Output. Phase keys (0,0), (239,60); Count Step keys (0,8), (120,12). Frame 180 has 24 shared-path members; disabled tracks restore 16. Grid with a zero count on one axis is the native Linear convention."},
      {"cloner_capture_camera", "Other seven stress owners hidden only after measurement; selected owner framed at maximum scale 0.7."},
      {"close_gaps_example", "Rectangle(160x120) -> Trim(start=0.075,end=0.925) -> Close Gaps -> Expand Stroke(width=6) -> Geometry Output. Distance keys (0,40), (239,100), Smooth Step keys (0,false), (120,true); frame 180 closes the trimmed corner with a smooth connector; disabled tracks restore the open corner."},
      {"bridge_example", "Rectangle(100x100) -> Trim(start=0.75,end=1), same edge translated X=160 -> Combine -> Bridge -> Expand Stroke(width=6) -> Geometry Output. Maximum Distance keys (0,40), (239,100), Curvature keys (0,-0.75), (239,0.75); frame 180 joins the sixty-unit gap with positive curvature; disabled tracks restore separate edges."},
      {"weld_example", "Rectangle(100x100) and the same geometry translated X=106 -> Combine -> Weld -> Geometry Output. Distance keys (0,2), (239,10); frame 180 welds the six-unit gap across both source members; disabled track restores distance 2 and the gap."},
      {"reverse_curve_example", "Rectangle(200x100) -> Reverse Curve -> Trim(end=0.35) -> Geometry Output; double reversal restores original traversal. Upstream width keys (0,200), (239,320); capture at frame 119, disabled track restores width 200. Reverse has no authored parameters."},
      {"path_offset_example", "Boolean Difference -> Path Offset -> Geometry Output; native Distance=8, Line Join=round. Keys: frame 0 (8, round), frame 239 (-12, miter); animated capture at frame 180; disabled capture restores distance base 8. Native fixed 10x miter guard."},
      {"memory_probe", memory_probe},
      {"workload_sha256", QString::fromLatin1(digest)}, {"objects", 8}, {"graph_nodes", int(8 * (operations_per_branch + 1))}, {"frame_start", 0}, {"frame_end", 239}, {"fps", 30},
      {"edited_property", QString::fromStdString(address.property)}, {"preview_values", "30 + sample * 0.25, sample=0..239"},
      {"keyed_equivalent", "Linear keys (frame 0, X=30), (frame 239, X=89.75); scrub frames 0..239"},
      {"warmup", "240 preview edits and release, then 240 keyed frames"}, {"warmup_observations", warmup_observations},
      {"quality", "Interactive; fresh Final comparison after every release/scrub"},
      {"camera", "Fit artboard after opening 530 px graph panel in 1600 x 1000 desktop"}, {"canvas_zoom_scale", zoom},
      {"capture_camera", "Frame selected owner, maximum scale 1.5; workload-overview.png retains the measured camera"},
      {"capture_canvas_zoom_scale", capture_zoom},
      {"topology", "Each owner: A=Rectangle(200x100), B=Rectangle(100x160) -> Transform(X=60); Blend Geometry(A,B,steps=3) -> Boolean Difference(B) -> Trim Curve(start=0.1,end=0.9) -> Expand Stroke(width=6) -> Resampler(uniform,spacing=8) -> Subdivide(divisions=2) -> Reverse Curve -> Weld(distance=2) -> Bridge(maximum_distance=100,curvature=0) -> Close Gaps(distance=10,smooth=false) -> Symmetry(axes=1,alternating,trim_overlap=false) -> Cloner(radial,count=256,radius=300) -> Geometry Output; other native defaults."},
      {"platform", motion_path_platform_metadata(*this)}, {"phases", phases}, {"layout_zero_regeneration", layout_stable},
      {"warm_resources", warm_resources}, {"final_resources", final_resources}, {"private_growth_bytes", private_growth},
      {"private_growth_limit_bytes", private_growth_limit}, {"live_growth_bytes", live_growth}, {"private_ceiling_bytes", private_ceiling},
      {"changed_operations_per_sample", int(changed_operations)}, {"reused_operations_per_sample", int(total_operations - changed_operations)},
      {"measurement", "Production editor command, graph panel refresh, Skia native submit and event pump including DeferredDelete delivery. Playback cache off. Cache identity checks outside timed path. Changed target operation identities account for all misses; all other operation identities must be reused. Resource snapshots include path/surface allocation counters and process allocator occupancy, not individual heap allocation events. GPU execution time and physical-input latency are not measured."}};
  playback.set_mode(previous_mode);
  QFile result(output + "/report.json");
  check(result.open(QIODevice::WriteOnly) && result.write(QJsonDocument(report).toJson()) > 0, "qualification report");
  QApplication::exit(failures.empty() ? 0 : 1);
}

}  // namespace vecto_desktop
