    // Production graph gestures feeding the viewport; not direct viewport key editing.
    if (arguments.contains("--motion-path-handle-evidence") ||
        arguments.contains("--motion-path-handle-continuous")) {
      constexpr std::size_t target = 3;
      const auto* track = editor_.session.document().find_base_animation_track(owners[target], kTransformPositionX);
      if (!check(track && track->keys.size() >= 3, "handle fixture track exists")) {
        QApplication::exit(1); return;
      }
      const auto original_track = *track;
      const TrackKeyRef key{track->id, track->keys[1].id};
      const TrackKeyRef next{track->id, track->keys[2].id};
      const auto setup_history = editor_.session.undo_size();
      // Event-pumping setup must not become an unobserved authored edit that
      // later masquerades as a tangent/undo failure. Keep the original oracle.
      const auto setup_unchanged = [&](const char* stage) {
        const bool intent_matches = DocumentCodec::encode(editor_.session.document()) == source;
        if (check(intent_matches && editor_.session.undo_size() == setup_history &&
            !editor_.session.transaction_active(), "handle setup preserves source intent and history")) return true;
        std::fprintf(stderr, "Motion path stress: setup integrity failed after %s\n", stage);
        const auto actual = std::filesystem::path((output + "/handle-setup-actual.vecto").toStdU16String());
        check(DocumentCodec::write_atomic(actual, editor_.session.document()).ok,
            "handle setup failure document output");
        QJsonObject report{{"passed", false}, {"stage", QString::fromUtf8(stage)},
            {"prepared_line_cache_disabled_requested",
                qEnvironmentVariable("VECTO_DISABLE_MOTION_LINE_CACHE") == QStringLiteral("1")},
            {"source_intent_matches", intent_matches},
            {"undo_before", static_cast<qint64>(setup_history)},
            {"undo_after", static_cast<qint64>(editor_.session.undo_size())},
            {"transaction_active", editor_.session.transaction_active()},
            {"target_track", QString::fromStdString(key.track.text())},
            {"target_key", QString::fromStdString(key.key.text())},
            {"expected_key_frame", original_track.keys[1].frame}};
        if (const auto* actual_track = editor_.session.document().find_base_animation_track(key.track))
          for (const auto& actual_key : actual_track->keys)
            if (actual_key.id == key.key) report.insert("actual_key_frame", actual_key.frame);
        QFile result(output + "/handle-setup-failure.json");
        check(result.open(QIODevice::WriteOnly), "handle setup failure report output");
        if (result.isOpen()) check(result.write(QJsonDocument(report).toJson()) > 0,
            "handle setup failure report write");
        QApplication::exit(1);
        return false;
      };
      if (!setup_unchanged("fixture entry")) return;
      check(editor_.timeline.select_timeline_key(key).ok &&
          editor_.timeline.select_timeline_key(next, SelectionGesture::add).ok &&
          editor_.timeline.set_preview_range(0, 300).ok && editor_.timeline.set_current_frame(150).ok,
          "handle evidence navigation setup");
      workspace_.animation_mode = true;
      workspace_.timeline_expanded = true;
      workspace_.timeline_height = 360;
      sync_panels(); apply_layout();
      auto* mode = timeline_->transport()->findChild<QComboBox*>(QStringLiteral("timelineMode"));
      if (!check(mode != nullptr, "production timeline mode exists")) { QApplication::exit(1); return; }
      mode->setCurrentIndex(1);
      auto* graph = dynamic_cast<FCurveCanvas*>(
          timeline_->transport()->findChild<QWidget*>(QStringLiteral("fcurveCanvas")));
      if (!check(graph && graph->isVisible(), "production graph is visible")) {
        QApplication::exit(1); return;
      }
      wait(100); graph->frameSelection();
      if (!setup_unchanged("graph framing")) return;
      check(editor_.timeline.select_timeline_key(key).ok && editor_.motion.set_motion_path_range(std::nullopt).ok,
          "single tangent owner and automatic viewport ranges");
      sync_panels(); canvas_->frame_selected(); wait(700);
      if (!setup_unchanged("single-key selection and viewport framing")) return;
      const auto history = editor_.session.undo_size();
      const auto playback = editor_.timeline.active_timeline(), preview = editor_.timeline.preview_timeline();
      const auto keys = editor_.timeline.timeline_selection().keys;
      const auto& job = canvas_->motion_path_diagnostic_job();
      const auto settle = [&] {
        QElapsedTimer timer; timer.start();
        while (job.busy() && timer.elapsed() < 60000) wait(2);
        return check(!job.busy() && !job.failed() && job.paths().size() == owners.size() &&
            std::ranges::all_of(job.paths(), [](const auto& path) { return path && !path->limited; }),
            "handle paths settle without limits");
      };
      if (!settle()) { QApplication::exit(1); return; }
      if (!setup_unchanged("initial path settle")) return;
      const auto original_paths = job.paths();
#include "motion_path_handle_continuous_evidence.inc"
      auto* overview = dynamic_cast<TimelineOverview*>(
          timeline_->transport()->findChild<QWidget*>(QStringLiteral("timelineOverview")));
      if (!check(overview != nullptr, "handle fixture mini-timeline exists")) {
        QApplication::exit(1); return;
      }
      QJsonArray gestures, states;
      bool paint_delivery_checked = false;
      const auto mouse = [&](QEvent::Type type, QPointF local, Qt::KeyboardModifiers modifiers) {
        const auto global = graph->mapToGlobal(local);
        gestures.append(QJsonObject{{"event", static_cast<int>(type)},
            {"local_x", local.x()}, {"local_y", local.y()},
            {"global_x", global.x()}, {"global_y", global.y()},
            {"control", modifiers.testFlag(Qt::ControlModifier)}});
        QMouseEvent event(type, local, global,
            type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, modifiers);
        const QPersistentModelIndex retained_row(object_manager_->tree()->model()->index(0, 0));
        const auto track_rebuilds = timeline_->transport()->structural_rebuild_count();
        const auto overview_rebuilds = overview->keyBuildCount();
        QEventLoop applied_loop;
        bool preview_applied = false;
        if (type == QEvent::MouseMove) {
          motion_path_handle_preview_observer_ = [&](bool begin) {
            if (!begin) { preview_applied = true; applied_loop.quit(); }
          };
        }
        QApplication::sendEvent(graph, &event);
        if (type == QEvent::MouseMove) {
          // Pointer moves are frame-coalesced. Stop pumping at the actual preview
          // callback, before testing delivery of the worker's queued completion.
          QTimer deadline;
          deadline.setSingleShot(true);
          QObject::connect(&deadline, &QTimer::timeout, &applied_loop, &QEventLoop::quit);
          deadline.start(2000);
          if (!preview_applied) applied_loop.exec();
          motion_path_handle_preview_observer_ = {};
          check(preview_applied, "coalesced handle input reaches the production preview callback");
          check(retained_row.isValid(), "tangent preview retains hierarchy row identity");
          check(timeline_->transport()->structural_rebuild_count() == track_rebuilds,
              "tangent preview retains timeline track structure");
          check(overview->keyBuildCount() == overview_rebuilds,
              "tangent preview retains mini-timeline key entries");
          if (!paint_delivery_checked) {
            // Deliberately hold queued UI delivery while this fixture's worker
            // finishes. Production must never wait for evaluation like this.
            std::this_thread::sleep_for(std::chrono::seconds(2));
            const bool pending = job.busy();
            bool delivered = false;
            canvas_->motion_path_completion_observer = [&](std::uint64_t sequence,
                std::int64_t, std::int64_t, const QJsonObject&, bool before_paint) {
              delivered |= before_paint && sequence != 0;
            };
            graph->repaint();
            canvas_->motion_path_completion_observer = {};
            states.append(QJsonObject{{"paint_boundary_probe", true}, {"pending_before_paint", pending},
                {"delivered_before_paint", delivered}, {"busy_after_paint", job.busy()}});
            // A fast worker may already have been consumed by the preview's
            // ordinary submission. Only an outstanding result needs paint-time
            // delivery; the sampled-path oracle below covers either route.
            check(!job.busy() && (!pending || delivered),
                "paint boundary presents the ready final path before queued wake delivery");
            paint_delivery_checked = true;
          }
        }
        wait(20);
      };
      const auto capture = [&](const QString& name) {
        wait(100);
        check(externally_composed_native_widget(*this).save(output + "/" + name + ".png"),
            "native graph and motion-path capture");
      };
      const auto equal_samples = [](const MotionPath& a, const MotionPath& b) {
        return a.range == b.range && a.cadence == b.cadence &&
            std::ranges::equal(a.samples, b.samples, [](const MotionPathSample& x, const MotionPathSample& y) {
              return x.frame == y.frame && x.world == y.world && x.valid == y.valid &&
                  x.break_before == y.break_before && x.timing_dot == y.timing_dot && x.keys == y.keys;
            });
      };
      const auto navigation_unchanged = [&] {
        check(editor_.timeline.current_frame() == 150 && editor_.timeline.active_timeline() == playback &&
            editor_.timeline.preview_timeline() == preview && !editor_.motion.motion_path_range() &&
            editor_.session.selection().ordered == owners && editor_.timeline.timeline_selection().keys == keys,
            "handle gestures preserve playhead, ranges and selections");
      };
      // Capture each held state only after its production refresh and worker settle.
      // These snapshots prove pre-release results, not continuous input-to-present latency.
      const auto inspect_held = [&](const QString& name, const auto& before_paths, std::size_t undo_count) {
        if (!settle()) return;
        // A full refresh must not repair stale sampled values, mixed text or
        // animation feedback left by the position-only preview route.
        const auto field_state = [&] {
          auto fields = attributes_panel_->transform_attributes()->findChildren<QDoubleSpinBox*>();
          const std::array<QDoubleSpinBox*, 2> quick_fields{
              quick_fields_->stroke_width(), object_manager_->opacity()};
          for (auto* field : quick_fields) fields.append(field);
          QJsonArray values;
          for (const auto* field : fields) values.append(QJsonObject{
              {"name", field->objectName()}, {"value", field->value()}, {"text", field->text()},
              {"enabled", field->isEnabled()}, {"tooltip", field->toolTip()},
              {"description", field->accessibleDescription()}, {"style", field->styleSheet()},
              {"animation_state", field->property("animationState").toString()},
              {"animation_status", field->property("animationStatusTip").toString()}});
          // The retained shell must match the ordinary refresh too, including
          // Basic/Object fields, text context, transport controls and diagnostics.
          const std::array<QWidget*, 5> retained_roots{
              attributes_panel_->slice001_controls(), attributes_panel_->object_properties(), context_->text_bar(), artistic_text_context_, timeline_->transport()};
          for (const auto* root : retained_roots) {
            for (const auto* control : root->findChildren<QWidget*>()) {
              QJsonObject state{{"root", root->objectName()}, {"name", control->objectName()},
                  {"hidden", control->isHidden()}, {"enabled", control->isEnabled()},
                  {"tooltip", control->toolTip()}, {"description", control->accessibleDescription()},
                  {"animation_state", control->property("animationState").toString()},
                  {"animation_status", control->property("animationStatusTip").toString()}};
              if (const auto* numeric = qobject_cast<const QDoubleSpinBox*>(control)) {
                state.insert("value", numeric->value()); state.insert("text", numeric->text());
              } else if (const auto* combo = qobject_cast<const QComboBox*>(control)) {
                state.insert("index", combo->currentIndex());
                QJsonArray items;
                for (int i = 0; i < combo->count(); ++i) items.append(combo->itemText(i));
                state.insert("items", items);
              } else if (const auto* check = qobject_cast<const QCheckBox*>(control)) {
                state.insert("checked", static_cast<int>(check->checkState()));
              } else if (const auto* button = qobject_cast<const QAbstractButton*>(control)) {
                state.insert("checked", button->isChecked()); state.insert("text", button->text());
              } else if (const auto* label = qobject_cast<const QLabel*>(control)) {
                state.insert("text", label->text());
              } else if (const auto* text = qobject_cast<const QLineEdit*>(control)) {
                state.insert("text", text->text()); state.insert("placeholder", text->placeholderText());
              } else continue;
              values.append(state);
            }
          }
          const std::array<QTreeView*, 2> retained_trees{
              object_manager_->tree(), timeline_->transport()->findChild<QTreeWidget*>()};
          for (auto* tree : retained_trees) if (tree) {
            const auto* model = tree->model();
            const auto visit = [&](auto&& self, const QModelIndex& parent) -> void {
              for (int index = 0; index < model->rowCount(parent); ++index) {
                const auto item = model->index(index, 0, parent);
                QJsonObject row{{"tree", tree->objectName()},
                    {"text", item.data().toString()}, {"tooltip", item.data(Qt::ToolTipRole).toString()},
                    {"selected", tree->selectionModel()->isSelected(item)}, {"expanded", tree->isExpanded(item)},
                    {"hidden", tree->isRowHidden(index, parent)},
                    {"id", item.data(Qt::UserRole).toString()}};
                for (int role = kHierarchyStyledRole; role <= kHierarchyPhysicsLabelRole; ++role)
                  row.insert(QString::number(role), QJsonValue::fromVariant(item.data(role)));
                values.append(row);
                self(self, item);
              }
            };
            visit(visit, {});
          }
          return values;
        };
        check(!graph->streamingPositionTangents(), "preview refresh scope ends at pointer-handler return");
        const auto preview_fields = field_state();
        const auto preview_overview = overview->grab().toImage();
        const auto preview_graph = graph->grab().toImage();
        sync_panels();
        check(overview->grab().toImage() == preview_overview,
            "held mini-timeline markers match a full model rebuild");
        check(graph->grab().toImage() == preview_graph,
            "held F-curve pixels match a full model refresh");
        // Exercise the real resize invalidation path to replace the cached
        // pixmap, then compare fresh storage against the reused tangent layer.
        const auto graph_size = graph->size();
        graph->resize(graph_size + QSize(1, 0));
        (void)graph->grab();
        graph->resize(graph_size);
        check(graph->grab().toImage() == preview_graph,
            "reused F-curve layer matches newly allocated layer pixels");
        const auto full_fields = field_state();
        if (!check(full_fields == preview_fields, "held preview fields and animation feedback match full refresh"))
          states.append(QJsonObject{{"refresh_before", preview_fields}, {"refresh_after", full_fields}});
        check(editor_.session.transaction_active() && editor_.session.undo_size() == undo_count,
            "held tangent edit has no committed undo entry");
        navigation_unchanged();
        for (std::size_t i = 0; i < owners.size(); ++i) {
          check(i == target ? job.paths()[i] != before_paths[i] : job.paths()[i] == before_paths[i],
              "held tangent edit replaces only the affected trajectory");
          check(job.paths()[i]->range == before_paths[i]->range &&
              job.paths()[i]->cadence == before_paths[i]->cadence,
              "held tangent edit retains automatic bounds and cadence");
        }
        const auto* current = editor_.session.document().find_base_animation_track(key.track);
        if (!check(current != nullptr, "edited track retained")) return;
        auto normalized = *current;
        normalized.keys[1].tangents = original_track.keys[1].tangents;
        check(normalized == original_track, "only selected key tangent intent changes on the target track");
        for (const auto& other : document.base_animation_tracks())
          if (other.id != key.track)
            check(editor_.session.document().find_base_animation_track(other.id) &&
                *editor_.session.document().find_base_animation_track(other.id) == other,
                "unrelated animation track intent retained");
        const auto input = MotionPathCache::input(editor_.motion.animation_display_document(), owners[target]);
        QJsonArray dots;
        std::size_t moved = 0, before_count = 0;
        double maximum_move = 0;
        for (const auto& sample : before_paths[target]->samples) before_count += sample.timing_dot;
        for (const auto& sample : job.paths()[target]->samples) {
          if (!sample.timing_dot) continue;
          const auto found = std::ranges::find_if(before_paths[target]->samples, [&](const auto& old) {
            return old.timing_dot && old.frame == sample.frame;
          });
          if (!check(found != before_paths[target]->samples.end(), "timing dot retains its frame identity")) continue;
          const auto expected = MotionPathCache::pivot(input, sample.frame);
          check(sample.valid && expected && std::hypot(sample.world.x - expected->x,
              sample.world.y - expected->y) < 1e-7, "held timing dots agree with sampled edited intent");
          const double distance = std::hypot(sample.world.x - found->world.x, sample.world.y - found->world.y);
          moved += distance > 1e-7; maximum_move = std::max(maximum_move, distance);
          dots.append(QJsonObject{{"frame", sample.frame}, {"before_x", found->world.x},
              {"before_y", found->world.y}, {"x", sample.world.x}, {"y", sample.world.y}});
        }
        check(static_cast<std::size_t>(dots.size()) == before_count && moved > 0,
            "timing dots redistribute before release without changing frame membership");
        const auto& path = *job.paths()[target];
        const auto& tangent = current->keys[1].tangents;
        states.append(QJsonObject{{"capture", name}, {"held", true}, {"range_first", path.range.first},
            {"range_last", path.range.last}, {"cadence", path.cadence}, {"moved_dots", static_cast<int>(moved)},
            {"maximum_world_movement", maximum_move}, {"outgoing_slope", tangent.outgoing},
            {"outgoing_weight", tangent.outgoing_weight}, {"dots", dots}});
        capture(name);
      };
      auto handle = graph->tangentPoint(key, false);
      if (!check(handle && graph->plotRect().contains(*handle), "ordinary outgoing tangent is visible")) {
        QApplication::exit(1); return;
      }
      capture("handle-before");
      if (!setup_unchanged("pre-gesture capture")) return;
      const double above = handle->y() - graph->plotRect().top();
      const double below = graph->plotRect().bottom() - handle->y();
      const double vertical = (above > below ? -1.0 : 1.0) * std::min(90.0, std::max(above, below) * 0.6);
      const QPointF first = *handle + QPointF(25, vertical * 0.5);
      const QPointF second = *handle + QPointF(50, vertical);
      check(graph->plotRect().contains(first) && graph->plotRect().contains(second),
          "ordinary drag stays inside the graph");
      mouse(QEvent::MouseButtonPress, *handle, Qt::NoModifier);
      mouse(QEvent::MouseMove, first, Qt::NoModifier);
      inspect_held("handle-drag-first", original_paths, history);
      const auto first_paths = job.paths();
      mouse(QEvent::MouseMove, second, Qt::NoModifier);
      inspect_held("handle-drag-second", first_paths, history);
      mouse(QEvent::MouseButtonRelease, second, Qt::NoModifier);
      check(!editor_.session.transaction_active() && editor_.session.undo_size() == history + 1 &&
          DocumentCodec::encode(editor_.session.document()) != source, "ordinary drag commits exactly one undo entry");
      if (!settle()) { QApplication::exit(1); return; }
      const auto committed = editor_.session.document();
      const auto committed_paths = job.paths();
      const auto committed_tangent = committed.find_base_animation_track(key.track)->keys[1].tangents;
      handle = graph->tangentPoint(key, false);
      const auto pivot = graph->keyPoint(key);
      if (!check(handle && pivot, "committed tangent remains available")) { QApplication::exit(1); return; }
      const QPointF reach = *pivot + (*handle - *pivot) * 1.35;
      check(graph->plotRect().contains(reach), "reach drag stays inside the graph");
      mouse(QEvent::MouseButtonPress, *handle, Qt::ControlModifier);
      mouse(QEvent::MouseMove, reach, Qt::ControlModifier);
      inspect_held("handle-weight-live", committed_paths, history + 1);
      const auto& weighted = editor_.session.document().find_base_animation_track(key.track)->keys[1].tangents;
      check(std::abs(weighted.outgoing_weight - committed_tangent.outgoing_weight * 1.35) < 1e-7 &&
          weighted.outgoing == committed_tangent.outgoing &&
          weighted.incoming_weight == committed_tangent.incoming_weight,
          "Ctrl drag changes temporal reach while preserving slope and opposite reach");
      QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
      QApplication::sendEvent(graph, &escape); wait(20);
      mouse(QEvent::MouseButtonRelease, reach, Qt::ControlModifier);
      check(editor_.session.document() == committed && editor_.session.undo_size() == history + 1 &&
          !editor_.session.transaction_active(), "Escape restores committed animation without history entry");
      if (settle()) for (std::size_t i = 0; i < owners.size(); ++i)
        check(equal_samples(*job.paths()[i], *committed_paths[i]), "Escape restores exact trajectory samples");
      capture("handle-weight-cancelled");
      check(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document()) == source &&
          editor_.session.undo_size() == history, "single undo restores original document");
      sync_panels(); wait(20);
      if (settle()) for (std::size_t i = 0; i < owners.size(); ++i)
        check(equal_samples(*job.paths()[i], *original_paths[i]), "undo restores exact source paths");
      capture("handle-undone");
      check(editor_.session.redo().ok && editor_.session.document() == committed, "redo restores committed tangent intent");
      sync_panels(); wait(20);
      if (settle()) for (std::size_t i = 0; i < owners.size(); ++i)
        check(equal_samples(*job.paths()[i], *committed_paths[i]), "redo restores committed paths");
      navigation_unchanged();
      QJsonObject report{{"passed", passed}, {"states", states}, {"gestures", gestures},
          {"prepared_line_cache_disabled_requested",
              qEnvironmentVariable("VECTO_DISABLE_MOTION_LINE_CACHE") == QStringLiteral("1")},
          {"target_owner", QString::fromStdString(owners[target].text())},
          {"input_method", "Qt pointer dispatch to production FCurveCanvas; no OS input injection"},
          {"capture_method", "Settled native composed snapshots while held; not continuous latency evidence"},
          {"performance_accepted", false}, {"memory_steady_state_accepted", false},
          {"window_width", width()}, {"window_height", height()}, {"dpr", devicePixelRatioF()},
          {"qt_build_cpu", QSysInfo::buildCpuArchitecture()}, {"kernel", QSysInfo::kernelVersion()}};
      QFile result(output + "/handle-report.json");
      check(result.open(QIODevice::WriteOnly), "handle evidence report output");
      if (result.isOpen()) check(result.write(QJsonDocument(report).toJson()) > 0, "handle evidence report write");
      QApplication::exit(passed ? 0 : 1); return;
    }
