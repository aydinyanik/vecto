      if (arguments.contains("--motion-path-handle-continuous")) {
        const bool attribution = arguments.contains("--motion-path-handle-attribution");
        motion_path_handle_full_refresh_ = arguments.contains("--motion-path-handle-full-refresh");
        motion_path_handle_transform_full_feedback_ =
            arguments.contains("--motion-path-handle-transform-full-feedback");
        motion_path_handle_full_shell_ = arguments.contains("--motion-path-handle-full-shell");
        const bool polling_baseline = arguments.contains("--motion-path-handle-polling");
        const bool queued_only = arguments.contains("--motion-path-handle-queued-only");
        if (polling_baseline || queued_only)
          canvas_->isolate_motion_path_completion_for_evidence(polling_baseline);
        // Correlation and frame JSON conversion occur outside the timed loops.
        // Opt-in attribution uses the existing JSON section timers during dispatch.
        // Retain immutable paths, bounded to 1024 observations per gesture.
        struct InputObservation {
          double due_ms{}, dispatch_ms{}, return_ms{};
          MotionPathCache::Input intent;
          QJsonObject timings;
          std::uint64_t presents{};
          double applied_ms{-1}, callback_return_ms{-1};
        };
        struct FrameObservation {
          double return_ms{};
          std::uint64_t sequence{};
          int latest_input{};
          std::shared_ptr<const MotionPath> path;
          bool stages_enabled{};
          bool line_attribution_enabled{};
          std::array<double, 10> stages{};
          std::array<vecto::renderer::RenderStageSpan, 4> render_calls{};
          std::array<std::uint64_t, 4> line_cache{};
          std::optional<vecto::application::MotionPathJobTrace::ResultKey> result;
        };
        using JobTrace = vecto::application::MotionPathJobTrace;
        struct CompletionObservation {
          std::uint64_t sequence{};
          std::int64_t begin_ns{}, end_ns{};
          QJsonObject sections;
          bool before_widget_paint{};
        };
        const auto percentile = [](std::vector<double> values, double fraction) {
          if (values.empty()) return 0.0;
          std::ranges::sort(values);
          return values[static_cast<std::size_t>(std::ceil(fraction * values.size())) - 1];
        };
        const auto summary = [&](const std::vector<double>& values) {
          return QJsonObject{{"count", static_cast<int>(values.size())},
              {"p50_ms", percentile(values, 0.50)}, {"p95_ms", percentile(values, 0.95)},
              {"p99_ms", percentile(values, 0.99)}, {"max_ms", percentile(values, 1.0)}};
        };
        QJsonArray phases;
        for (const bool control : {false, true}) {
          const auto handle = graph->tangentPoint(key, false);
          const auto pivot = graph->keyPoint(key);
          if (!check(handle && pivot && graph->plotRect().contains(*handle),
              "continuous gesture handle available")) { QApplication::exit(1); return; }
          const auto baseline_paths = job.paths();
          const auto baseline = editor_.session.document();
          const auto baseline_input = MotionPathCache::input(editor_.motion.animation_display_document(), owners[target]);
          const auto baseline_history = editor_.session.undo_size();
          const auto modifiers = control ? Qt::ControlModifier : Qt::NoModifier;
          const auto dispatch = [&](QEvent::Type type, QPointF point) {
            QMouseEvent event(type, point, graph->mapToGlobal(point),
                type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, modifiers);
            QApplication::sendEvent(graph, &event);
          };
          const double above = handle->y() - graph->plotRect().top();
          const double below = graph->plotRect().bottom() - handle->y();
          const double vertical = (above > below ? -1.0 : 1.0) *
              std::min(70.0, std::max(above, below) * 0.4);
          const double horizontal = std::min(35.0, (graph->plotRect().right() - handle->x()) * 0.4);
          std::vector<InputObservation> inputs;
          std::vector<FrameObservation> frames;
          inputs.reserve(120); frames.reserve(1024);
          std::int64_t origin_ns{};
          const auto elapsed_ms = [&] { return (JobTrace::now_ns() - origin_ns) / 1e6; };
          std::vector<CompletionObservation> completions;
          if (attribution) completions.reserve(1024);
          int latest_input = -1;
          std::uint64_t callback_presents_before{};
          // Pointer moves are frame-coalesced. Observe authored intent when the
          // production preview applies it, not when dispatch merely queues it.
          motion_path_handle_preview_observer_ = [&](bool begin) {
            if (latest_input < 0) return;
            auto& input = inputs[latest_input];
            if (begin) {
              input.intent = MotionPathCache::input(editor_.motion.animation_display_document(), owners[target]);
              input.applied_ms = elapsed_ms();
              callback_presents_before = canvas_->metrics().frames_presented;
              if (attribution) motion_path_handle_timings_ = &input.timings;
            } else {
              input.callback_return_ms = elapsed_ms();
              input.presents += canvas_->metrics().frames_presented - callback_presents_before;
              motion_path_handle_timings_ = nullptr;
            }
          };
          bool overflow = false;
          bool retained_ranges = true, retained_unrelated = true;
          canvas_->motion_path_present_observer = [&](std::uint64_t sequence,
              const vecto::renderer::CanvasOverlay& overlay) {
            const double now = elapsed_ms();
            if (frames.size() == 1024) { overflow = true; return; }
            for (const auto& path : overlay.motion_paths) {
              const auto before = std::ranges::find_if(baseline_paths,
                  [&](const auto& candidate) { return candidate->owner == path->owner; });
              if (before == baseline_paths.end()) { retained_ranges = false; continue; }
              retained_ranges &= path->range == (*before)->range && path->cadence == (*before)->cadence;
              if (path->owner != owners[target]) retained_unrelated &= path == *before;
            }
            for (const auto& path : overlay.motion_paths) if (path->owner == owners[target]) {
              FrameObservation frame{now, sequence, latest_input, path};
              if (attribution) {
                frame.result = job.traced_result_for(path);
                const auto metrics = canvas_->metrics();
                const auto& stages = metrics.last_render_stages;
                frame.stages_enabled = stages.enabled;
                frame.line_attribution_enabled = stages.motion_line_attribution_enabled;
                frame.line_cache = {stages.motion_line_cache_hits, stages.motion_line_cache_misses,
                    stages.motion_line_cache_entries, stages.motion_line_cache_bytes};
                frame.stages = {stages.prepare_ms, stages.display_ms, stages.motion_lines_ms,
                    stages.motion_markers_ms, stages.flush_ms, stages.present_ms,
                    metrics.last_renderer_duration_ms, metrics.last_overlay_duration_ms,
                    stages.motion_line_prepare_ms, stages.motion_line_submit_ms};
                frame.render_calls = {stages.acquire_image, stages.flush_submit,
                    stages.queue_present, stages.signal_frame_fence};
              }
              frames.push_back(std::move(frame)); break;
            }
          };
          if (attribution) {
            canvas_->begin_motion_path_trace();
            canvas_->motion_path_completion_observer = [&](std::uint64_t sequence,
                std::int64_t begin, std::int64_t end, const QJsonObject& sections, bool before_widget_paint) {
              if (completions.size() == 1024) { overflow = true; return; }
              completions.push_back({sequence, begin, end, sections, before_widget_paint});
            };
          }
          origin_ns = JobTrace::now_ns();
          MotionPathUiEventTrace ui_events;
          if (arguments.contains("--motion-path-handle-ui-events")) {
            ui_events.events.reserve(MotionPathUiEventTrace::capacity);
            ui_events.stages.reserve(MotionPathUiEventTrace::capacity);
            MotionPathUiEventTrace::active = &ui_events;
          }
          dispatch(QEvent::MouseButtonPress, *handle);
          QPointF last = *handle;
          // Absolute 60 Hz deadlines; late callbacks send one update, never a burst.
          // Delay is recorded rather than silently redefining the target cadence.
          QTimer input_timer;
          input_timer.setTimerType(Qt::PreciseTimer);
          input_timer.setSingleShot(true);
          QEventLoop loop;
          const auto send_next = [&] {
            const int index = static_cast<int>(inputs.size());
            const double amount = 0.15 + 0.85 * (index + 1) / 120.0;
            last = control ? *pivot + (*handle - *pivot) * (1.0 + 0.30 * amount)
                : *handle + QPointF(horizontal * amount, vertical * amount);
            if (!graph->plotRect().contains(last)) {
              check(false, "continuous pointer stays inside graph"); loop.quit(); return;
            }
            latest_input = index;
            const double begin = elapsed_ms();
            inputs.push_back({(index + 1) * (1000.0 / 60.0), begin, 0, {}, {}});
            inputs.back().intent = MotionPathCache::input(editor_.motion.animation_display_document(), owners[target]);
            dispatch(QEvent::MouseMove, last);
            inputs.back().return_ms = elapsed_ms();
            if (inputs.size() == 120) {
              // Bounded drain while still held, excluded from continuous cadence metrics.
              QTimer::singleShot(1000, &loop, &QEventLoop::quit);
            } else {
              const double due = (inputs.size() + 1) * (1000.0 / 60.0);
              input_timer.start(std::max(1, static_cast<int>(std::ceil(due - elapsed_ms()))));
            }
          };
          connect(&input_timer, &QTimer::timeout, &loop, send_next);
          input_timer.start(std::max(1, static_cast<int>(std::ceil(1000.0 / 60.0 - elapsed_ms()))));
          loop.exec();
          motion_path_handle_preview_observer_ = {};
          motion_path_handle_timings_ = nullptr;
          MotionPathUiEventTrace::active = nullptr;
          check(!ui_events.overflow, "bounded UI event observations");
          check(!ui_events.stage_overflow, "bounded F-curve paint stage observations");
          if (arguments.contains("--motion-path-handle-ui-events"))
            check(std::ranges::any_of(ui_events.stages, [](const auto& stage) {
              return std::string_view(stage.name) == "fcurve.layer_render";
            }), "F-curve layer paint stages observed during continuous input");
          canvas_->motion_path_present_observer = {};
          canvas_->motion_path_completion_observer = {};
          const auto trace = attribution ? canvas_->end_motion_path_trace() : JobTrace{};
          check(!trace.overflow, "bounded job lifecycle observations");
          check(!overflow && inputs.size() == 120, "bounded continuous input and frame observations");
          check(retained_ranges && retained_unrelated, "every observed frame retains ranges and unrelated paths");
          check(editor_.session.transaction_active() && editor_.session.undo_size() == baseline_history,
              "continuous held updates do not commit history");
          const bool completed_while_held = !job.busy() && !job.failed();
          check(completed_while_held, "last held revision completes within bounded drain");
          // Correlate each distinct submitted path against complete sampled input intent.
          // Pointer identity caches the result, including unmatched baseline/stale paths.
          std::map<const MotionPath*, int> matches;
          std::vector<double> first_frame(inputs.size(), -1.0), dispatch_cost, lateness, intervals, latency;
          QJsonArray frame_rows, input_rows;
          double previous_frame = -1;
          for (const auto& frame : frames) {
            auto found = matches.find(frame.path.get());
            if (found == matches.end()) {
              int match = -1;
              for (int i = frame.latest_input; i >= 0 && match < 0; --i) {
                const bool agrees = std::ranges::all_of(frame.path->samples, [&](const auto& sample) {
                  const auto expected = MotionPathCache::pivot(inputs[i].intent, sample.frame);
                  return sample.valid && expected && std::hypot(sample.world.x - expected->x,
                      sample.world.y - expected->y) < 1e-7;
                });
                if (agrees && !frame.path->samples.empty()) match = i;
              }
              found = matches.emplace(frame.path.get(), match).first;
            }
            const int match = found->second;
            if (match >= 0 && first_frame[match] < 0) first_frame[match] = frame.return_ms;
            const bool during_input = !inputs.empty() && frame.return_ms >= inputs.front().dispatch_ms &&
                frame.return_ms <= inputs.back().return_ms;
            if (during_input) {
              if (previous_frame >= 0) intervals.push_back(frame.return_ms - previous_frame);
              previous_frame = frame.return_ms;
            }
            frame_rows.append(QJsonObject{{"present_sequence", static_cast<double>(frame.sequence)},
                {"present_return_ms", frame.return_ms}, {"latest_dispatched_input", frame.latest_input},
                {"matched_input", match}, {"during_input", during_input}});
            if (attribution) {
              auto row = frame_rows.last().toObject();
              QJsonObject stages;
               const char* names[]{"prepare_ms", "display_ms", "motion_lines_ms", "motion_markers_ms",
                   "flush_ms", "present_ms", "renderer_ms", "overlay_ms",
                   "motion_line_prepare_ms", "motion_line_submit_ms"};
               for (std::size_t i = 0; i < frame.stages.size(); ++i) {
                 if (i >= 8 && !frame.line_attribution_enabled) continue;
                 stages.insert(QString::fromLatin1(names[i]), frame.stages[i]);
               }
               row.insert("render_stages_enabled", frame.stages_enabled);
               row.insert("motion_line_attribution_enabled", frame.line_attribution_enabled);
               if (frame.line_attribution_enabled) {
                 QJsonObject cache;
                 const char* cache_names[]{"hits", "misses", "entries", "bytes"};
                 for (std::size_t i = 0; i < frame.line_cache.size(); ++i)
                   cache.insert(QString::fromLatin1(cache_names[i]), static_cast<double>(frame.line_cache[i]));
                 row.insert("motion_line_cache", cache);
               }
               row.insert("render_stages", stages);
               QJsonObject calls;
               const char* call_names[]{"acquire_image", "flush_submit", "queue_present", "signal_frame_fence"};
               for (std::size_t i = 0; i < frame.render_calls.size(); ++i) {
                 const auto& call = frame.render_calls[i];
                 if (!call.begin_ns) continue;
                 calls.insert(QString::fromLatin1(call_names[i]), QJsonObject{
                     {"begin_ms", (call.begin_ns - origin_ns) / 1e6},
                     {"return_ms", (call.end_ns - origin_ns) / 1e6},
                     {"wall_ms", (call.end_ns - call.begin_ns) / 1e6},
                     {"thread_cpu_ms", call.thread_cpu_ns >= 0 ? QJsonValue(call.thread_cpu_ns / 1e6) : QJsonValue()}});
               }
               row.insert("render_calls", calls);
              if (frame.result) {
                const auto consumed = std::ranges::find_if(trace.events, [&](const auto& event) {
                  return event.generation == frame.result->generation &&
                      event.phase == static_cast<int>(frame.result->refined) &&
                      std::string_view(event.stage) == "consumed";
                });
                check(consumed != trace.events.end() &&
                    (consumed->time_ns - origin_ns) / 1e6 <= frame.return_ms,
                    "submitted path provenance identifies an earlier consumed result");
                row.insert("job_generation", static_cast<double>(frame.result->generation));
                row.insert("job_refined", frame.result->refined);
              }
              frame_rows.replace(frame_rows.size() - 1, row);
            }
          }
          int unobserved = 0, continuous_matches = 0, unchanged_inputs = 0, unobserved_changes = 0;
          for (std::size_t i = 0; i < inputs.size(); ++i) {
            const auto& input = inputs[i];
            const bool changed = input.intent != (i ? inputs[i - 1].intent : baseline_input);
            unchanged_inputs += !changed;
            dispatch_cost.push_back(input.return_ms - input.dispatch_ms);
            lateness.push_back(std::max(0.0, input.dispatch_ms - input.due_ms));
            if (first_frame[i] < 0) { ++unobserved; unobserved_changes += changed; }
            else {
              latency.push_back(first_frame[i] - input.dispatch_ms);
              continuous_matches += first_frame[i] <= inputs.back().return_ms;
            }
            input_rows.append(QJsonObject{{"input", static_cast<int>(i)}, {"due_ms", input.due_ms},
                {"dispatch_ms", input.dispatch_ms}, {"handler_return_ms", input.return_ms},
                {"intent_changed", changed},
                {"first_matching_present_return_ms", first_frame[i]}});
            if (attribution) {
              auto row = input_rows.last().toObject();
              QJsonArray generations;
              for (const auto& event : trace.events) {
                const double time = (event.time_ns - origin_ns) / 1e6;
                if (std::string_view(event.stage) == "requested" &&
                    time >= input.applied_ms && time <= input.callback_return_ms)
                  generations.append(static_cast<double>(event.generation));
              }
              row.insert("requested_job_generations", generations);
              row.insert("timings", input.timings);
              row.insert("handler_presents", static_cast<double>(input.presents));
              check(input.timings.value("callback_count").toInt() == (changed ? 1 : 0),
                  "one measured callback per changed input and none for no-ops");
              if (changed) check(input.timings.value("position_tangent_preview").toBool() ==
                  !motion_path_handle_full_refresh_, "changed callback uses expected preview route");
              row.insert("applied_ms", input.applied_ms);
              row.insert("callback_return_ms", input.callback_return_ms);
              row.insert("queue_delay_ms", input.applied_ms < 0 ? 0 : input.applied_ms - input.dispatch_ms);
              input_rows.replace(input_rows.size() - 1, row);
            }
          }
          check(!first_frame.empty() && first_frame.back() >= 0, "final held input reaches matching submitted frame");
          check(continuous_matches > 1, "multiple matching paths submitted during continuous input");
          const auto restored_samples = [](const MotionPath& a, const MotionPath& b) {
            return a.range == b.range && a.cadence == b.cadence &&
                std::ranges::equal(a.samples, b.samples, [](const auto& x, const auto& y) {
                  return x.frame == y.frame && x.world == y.world && x.valid == y.valid &&
                      x.break_before == y.break_before && x.timing_dot == y.timing_dot && x.keys == y.keys;
                });
          };
          for (std::size_t i = 0; i < owners.size(); ++i) {
            check(job.paths()[i]->range == baseline_paths[i]->range &&
                job.paths()[i]->cadence == baseline_paths[i]->cadence, "continuous bounds and cadence retained");
            if (i != target) check(job.paths()[i] == baseline_paths[i], "unrelated trajectory identity retained");
          }
          QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
          QApplication::sendEvent(graph, &escape);
          dispatch(QEvent::MouseButtonRelease, last);
          check(editor_.session.document() == baseline && editor_.session.undo_size() == baseline_history &&
              !editor_.session.transaction_active(), "continuous Escape restores intent and history");
          if (settle()) for (std::size_t i = 0; i < owners.size(); ++i)
            check(restored_samples(*job.paths()[i], *baseline_paths[i]), "continuous Escape restores paths");
          check(editor_.timeline.current_frame() == 150 && editor_.timeline.active_timeline() == playback &&
              editor_.timeline.preview_timeline() == preview && !editor_.motion.motion_path_range() &&
              editor_.session.selection().ordered == owners && editor_.timeline.timeline_selection().keys == keys,
              "continuous gestures preserve navigation and selection");
          QJsonObject attribution_summary;
          if (attribution) {
            std::map<QString, std::vector<double>> samples;
            for (const auto& value : input_rows) {
              const auto row = value.toObject();
              samples["queue_delay_ms"].push_back(row.value("queue_delay_ms").toDouble());
              const auto timings = row.value("timings").toObject();
              for (auto it = timings.begin(); it != timings.end(); ++it) {
                if (it.key() == "callback_count") continue;
                if (it.value().isDouble()) samples[it.key()].push_back(it.value().toDouble());
                else {
                  const auto sections = it.value().toObject();
                  for (auto section = sections.begin(); section != sections.end(); ++section)
                    if (section.value().isDouble())
                      samples[it.key() + "/" + section.key()].push_back(section.value().toDouble());
                }
              }
            }
            for (const auto& value : frame_rows) {
              const auto row = value.toObject();
              if (!row.value("during_input").toBool()) continue;
              check(row.value("render_stages_enabled").toBool(), "attribution render stages enabled");
              const auto stages = row.value("render_stages").toObject();
              for (auto it = stages.begin(); it != stages.end(); ++it)
                samples["render/" + it.key()].push_back(it.value().toDouble());
            }
            for (const auto& [name, values] : samples) attribution_summary.insert(name, summary(values));
          }
          QJsonArray job_events, job_resolves, completion_rows;
          for (const auto& event : trace.events)
            job_events.append(QJsonObject{{"generation", static_cast<double>(event.generation)},
                {"phase", event.phase}, {"stage", QString::fromLatin1(event.stage)},
                {"time_ms", (event.time_ns - origin_ns) / 1e6},
                {"thread_cpu_ms", event.thread_cpu_ns >= 0
                    ? QJsonValue(event.thread_cpu_ns / 1e6) : QJsonValue(QJsonValue::Null)}});
          for (const auto& resolve : trace.resolves) {
            QJsonArray boundaries;
            for (const auto at : resolve.stage_end_ns)
              boundaries.append(at ? QJsonValue((at - origin_ns) / 1e6) : QJsonValue(QJsonValue::Null));
            job_resolves.append(QJsonObject{{"generation", static_cast<double>(resolve.generation)},
                {"phase", resolve.phase}, {"owner_index", static_cast<double>(resolve.owner_index)},
                {"begin_ms", (resolve.begin_ns - origin_ns) / 1e6},
                {"return_ms", (resolve.end_ns - origin_ns) / 1e6},
                {"thread_cpu_ms", resolve.thread_cpu_ns >= 0
                    ? QJsonValue(resolve.thread_cpu_ns / 1e6) : QJsonValue(QJsonValue::Null)},
                {"stage_end_ms", boundaries}, {"builds", static_cast<double>(resolve.builds)},
                {"probes", static_cast<double>(resolve.probes)},
                {"evaluations", static_cast<double>(resolve.evaluations)},
                {"shared_hits", static_cast<double>(resolve.shared_hits)}});
          }
          for (const auto& completion : completions)
            completion_rows.append(QJsonObject{{"present_sequence", static_cast<double>(completion.sequence)},
                {"begin_ms", (completion.begin_ns - origin_ns) / 1e6},
                {"return_ms", (completion.end_ns - origin_ns) / 1e6},
                {"before_widget_paint", completion.before_widget_paint},
                {"sections", completion.sections}});
          QJsonArray ui_event_rows;
          for (const auto& event : ui_events.events)
            ui_event_rows.append(QJsonObject{{"begin_ms", (event.begin_ns - origin_ns) / 1e6},
                {"return_ms", (event.end_ns - origin_ns) / 1e6}, {"type", event.type},
                {"depth", event.depth}, {"receiver_class", QString::fromLatin1(event.receiver_class)},
                {"receiver_name", event.receiver_name}});
          QJsonArray ui_stage_rows;
          for (const auto& stage : ui_events.stages)
            ui_stage_rows.append(QJsonObject{{"begin_ms", (stage.begin_ns - origin_ns) / 1e6},
                {"return_ms", (stage.end_ns - origin_ns) / 1e6},
                {"thread_cpu_ms", stage.thread_cpu_ns >= 0
                    ? QJsonValue(stage.thread_cpu_ns / 1e6) : QJsonValue(QJsonValue::Null)},
                {"stage", QString::fromLatin1(stage.name)}});
          phases.append(QJsonObject{{"gesture", control ? "control_reach" : "ordinary_slope"},
              {"ui_events", ui_event_rows}, {"ui_event_trace_overflow", ui_events.overflow},
              {"ui_stages", ui_stage_rows}, {"ui_stage_trace_overflow", ui_events.stage_overflow},
              {"job_events", job_events}, {"job_trace_overflow", trace.overflow},
              {"job_resolves", job_resolves}, {"target_owner_index", static_cast<double>(target)},
              {"observation_overflow", overflow},
              {"completion_submissions", completion_rows},
              {"attribution", attribution_summary},
              {"inputs", input_rows}, {"frames", frame_rows}, {"dispatch_cost", summary(dispatch_cost)},
              {"schedule_lateness", summary(lateness)}, {"present_return_intervals", summary(intervals)},
              {"dispatch_to_matching_present_return", summary(latency)},
              {"unobserved_inputs", unobserved}, {"matching_updates_during_input", continuous_matches},
              {"unchanged_inputs", unchanged_inputs}, {"unobserved_changed_inputs", unobserved_changes},
              {"all_observed_ranges_retained", retained_ranges},
              {"all_observed_unrelated_paths_retained", retained_unrelated},
              {"last_revision_completed_while_held", completed_while_held},
              {"application_60hz_budget_met", unobserved_changes == 0 && !latency.empty() &&
                  percentile(latency, 0.95) <= 1000.0 / 60.0 &&
                  percentile(intervals, 0.95) <= 1000.0 / 60.0 &&
                  percentile(lateness, 0.95) <= 1000.0 / 60.0}});
        }
        QJsonObject report{{"passed", passed}, {"phases", phases}, {"target_hz", 60},
            {"platform", motion_path_platform_metadata(*this)},
            {"prepared_line_cache_disabled_requested",
                qEnvironmentVariable("VECTO_DISABLE_MOTION_LINE_CACHE") == QStringLiteral("1")},
            {"post_slot_completion_disabled_requested",
                qEnvironmentVariable("VECTO_DISABLE_MOTION_PATH_POST_SLOT_COMPLETION") == QStringLiteral("1")},
            {"fcurve_playhead_bands_disabled_requested",
                qEnvironmentVariableIntValue("VECTO_DISABLE_FCURVE_PLAYHEAD_BANDS") == 1},
            {"input_method", "Qt timer and synchronous production pointer dispatch; not OS input"},
#ifdef _WIN32
            {"endpoint", "Successful DXGI Present return; not GPU completion or DWM display"},
#else
            {"endpoint", "Successful Vulkan presentation submission return; not GPU completion or compositor display"},
#endif
            {"correlation", "Immutable submitted path identity, matched offline against all sampled input intent"},
            {"presentation_trace_available", false}, {"performance_accepted", false},
            {"section_attribution_enabled", attribution},
             {"job_clock", "std::chrono::steady_clock; phase-relative milliseconds"},
             {"render_call_clock", "std::chrono::steady_clock; phase-relative milliseconds; Linux CLOCK_THREAD_CPUTIME_ID"},
            {"full_refresh_baseline", motion_path_handle_full_refresh_},
            {"transform_full_feedback_baseline", motion_path_handle_transform_full_feedback_},
            {"full_shell_baseline", motion_path_handle_full_shell_},
            {"polling_completion_baseline", polling_baseline},
            {"queued_only_completion_baseline", queued_only && !polling_baseline},
            {"ui_event_attribution_enabled", arguments.contains("--motion-path-handle-ui-events")},
            {"ui_stage_attribution", "Inclusive steady-clock spans; nested stages must not be added; thread_cpu_ms uses Linux CLOCK_THREAD_CPUTIME_ID, null if unavailable"},
            {"window_width", width()}, {"window_height", height()}, {"dpr", devicePixelRatioF()}};
        QFile result(output + "/handle-continuous-report.json");
        check(result.open(QIODevice::WriteOnly), "continuous report output");
        if (result.isOpen()) check(result.write(QJsonDocument(report).toJson()) > 0, "continuous report write");
        QApplication::exit(passed ? 0 : 1); return;
      }
