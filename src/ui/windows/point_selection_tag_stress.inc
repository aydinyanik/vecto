  bool run_point_selection_tag_stress(const QString& output) {
    using namespace vecto::core;
    Document document = Document::make_new();
    PathContourIntent contour{make_uuid_v7()};
    for (int i = 0; i < 5000; ++i) {
      contour.anchors.push_back({make_uuid_v7(),
          {100.0 + (i % 100) * 10.0, 100.0 + (i / 100) * 10.0}});
      if (i) contour.segments.push_back(make_uuid_v7());
    }
    const auto owner = document.create_path({document.artboard().id, {}, 0}, {}, {contour});
    for (int i = 0; i < 100; ++i) (void)document.create_rectangle({1600.0, 1200.0 + i * 10});
    const auto fixture = std::filesystem::path(output.toStdWString()) / "stress-5000.vecto";
    if (!DocumentCodec::write_atomic(fixture, document).ok || !editor_.session.open(fixture).ok) return false;
    (void)editor_.session.set_selection(owner);
    canvas_->activate_node_tool();
    if (!editor_.point_tags.create_point_selection_tag("5,000 anchor stress").ok ||
        !editor_.point_tags.edit_point_tag_members(PointMembershipAction::invert).ok ||
        !editor_.point_tags.set_point_tag_editing(true).ok) return false;
    sync_panels(); canvas_->submit_scene();
    const auto first = canvas_->view_point_for_world({70, 70});
    const auto move = [&](QPointF position) {
      QMouseEvent event(QEvent::MouseMove, position, canvas_->mapToGlobal(position.toPoint()),
          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    QMouseEvent press(QEvent::MouseButtonPress, first, canvas_->mapToGlobal(first.toPoint()),
        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &press);
    for (int i = 0; i < 120; ++i)
      move(canvas_->view_point_for_world({1150.0 + i % 2, 620.0}));
    const auto baseline = editor_.frame.metrics();
    const auto render_baseline = canvas_->metrics();
    const auto revision = editor_.session.document().mutation_revision();
    const auto history = editor_.session.undo_size();
    std::vector<double> times, render_times, overlay_times;
    for (int run = 0; run < 10; ++run) for (int sample = 0; sample < 60; ++sample) {
      const auto begin = std::chrono::steady_clock::now();
      move(canvas_->view_point_for_world({1120.0 + sample, 620.0 + sample % 8}));
      times.push_back(std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - begin).count());
      render_times.push_back(canvas_->metrics().last_renderer_duration_ms);
      overlay_times.push_back(canvas_->metrics().last_overlay_duration_ms);
    }
    const auto evaluated = editor_.frame.metrics();
    const auto rendered = canvas_->metrics();
    std::ranges::sort(times); std::ranges::sort(render_times);
    std::ranges::sort(overlay_times);
    const bool unchanged = revision == editor_.session.document().mutation_revision() &&
        history == editor_.session.undo_size() && baseline.source_path_evaluations == evaluated.source_path_evaluations &&
        baseline.path_misses == evaluated.path_misses &&
        baseline.cumulative_duration_ms == evaluated.cumulative_duration_ms;
    QJsonObject result{
        {QStringLiteral("anchors"), 5000}, {QStringLiteral("unrelated_objects"), 100},
        {QStringLiteral("warmup_frames"), 120}, {QStringLiteral("runs"), 10},
        {QStringLiteral("samples"), 600}, {QStringLiteral("pointer_submit_p95_ms"), times[570]},
        {QStringLiteral("renderer_p95_ms"), render_times[570]},
        {QStringLiteral("overlay_draw_p95_ms"), overlay_times[570]},
        {QStringLiteral("evaluation_delta_ms"), evaluated.cumulative_duration_ms - baseline.cumulative_duration_ms},
        {QStringLiteral("source_path_evaluation_delta"), double(evaluated.source_path_evaluations - baseline.source_path_evaluations)},
        {QStringLiteral("path_cache_miss_delta"), double(evaluated.path_misses - baseline.path_misses)},
        {QStringLiteral("skia_path_resources_created_delta"), double(rendered.skia_path_resources_created - render_baseline.skia_path_resources_created)},
        {QStringLiteral("frames_presented"), double(rendered.frames_presented - render_baseline.frames_presented)},
        {QStringLiteral("document_and_history_unchanged"), unchanged},
        {QStringLiteral("memory_and_gpu_surface_allocations"), QStringLiteral("not instrumented")}};
    QFile file(output + QStringLiteral("/performance.json"));
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(result).toJson());
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &escape);
    canvas_->submit_scene(); settle_compositor_for_capture();
    externally_composed_native_widget(*this).save(output + QStringLiteral("/stress-5000.png"));
    std::fprintf(stdout, "Point tag viewport p95 input+submit %.3f ms, presenter %.3f ms; 600 frames, 5000 anchors, unchanged=%d\n",
        times[570], render_times[570], unchanged);
    return unchanged && times[570] <= 16.67;
  }
