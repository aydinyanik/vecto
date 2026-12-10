#include "desktop_harness_window.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto_desktop {

void DesktopHarnessWindow::run_node_graph_viewer_smoke(const QString& output) {
  using namespace vecto::core;
  smoke_ = true; bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Node Viewer: %s\n", label); } return ok;
  };
#ifdef __linux__
  if (QApplication::arguments().contains("--resize-damage") ||
      QApplication::arguments().contains("--resize-perf") ||
      QApplication::arguments().contains("--window-edge-perf")) {
    QProcess locked;
    locked.start("gdbus", {"call", "--session", "--dest", "org.gnome.ScreenSaver",
        "--object-path", "/org/gnome/ScreenSaver", "--method", "org.gnome.ScreenSaver.GetActive"});
    if (locked.waitForFinished(1500) && locked.exitCode() == 0 &&
        locked.readAllStandardOutput().trimmed() == "(true,)") {
      check(false, "unlock the desktop before measuring native resize/input responsiveness");
      QApplication::exit(1); return;
    }
  }
#endif
  if (!check(QDir().mkpath(output), "capture directory")) { QApplication::exit(1); return; }
  auto document = Document::make_new(); const auto owner = document.create_rectangle(Point{400, 300});
  NodeGraphTag graph; graph.id = make_uuid_v7(); graph.name = "Viewer";
  PropertyGraphNode shape; shape.id = make_uuid_v7(); shape.position = {0, 0};
  check(configure_graph_native(shape, "circle"), "geometry source");
  PropertyGraphNode color; color.id = make_uuid_v7(); color.kind = PropertyGraphNodeKind::color;
  color.position = {0, 330}; color.input_values = {1, .02, .01, 1, 0};
  graph.nodes = {shape, color}; check(document.replace_node_graphs(owner, {graph}), "graph fixture");
  const auto fixture = std::filesystem::path((output + "/workload.vecto").toStdU16String());
  if (!check(DocumentCodec::write_atomic(fixture, document).ok && editor_.session.open(fixture).ok, "open fixture")) { QApplication::exit(1); return; }
  const NodeGraphRef ref{owner, graph.id}; check(editor_.node_graphs.view_graph_node(ref, shape.id).ok, "geometry Viewer");
  resize(1600, 1000); workspace_.animation_mode = true; workspace_.timeline_expanded = true; workspace_.timeline_height = 530;
  apply_layout(); raise(); activateWindow(); timeline_->transport()->setNodeGraph(ref); sync_panels();
  auto* preview = dynamic_cast<NodeGraphViewerCanvas*>(timeline_->transport()->findChild<QWidget*>("nodeGraphViewerCanvas"));
  if (!check(preview != nullptr, "production Viewer renderer")) { QApplication::exit(1); return; }
  const auto check_alignment = [&] {
    for (QWidget* widget : {static_cast<QWidget*>(preview), static_cast<QWidget*>(canvas_)}) {
      const auto* native = widget->windowHandle();
      const auto delta = native ? native->mapToGlobal(QPoint{}) - widget->mapToGlobal(QPoint{}) : QPoint{2, 2};
      check(native && native->size() == widget->size() && std::abs(delta.x()) <= 1 && std::abs(delta.y()) <= 1,
          "native canvas stays aligned with its panel throughout grow/shrink");
      if (!check(widget->parentWidget()->rect().contains(widget->geometry()), "native canvas stays inside its panel"))
        qWarning() << widget->objectName() << widget->geometry() << "parent" << widget->parentWidget()->rect();
    }
  };
  const auto capture = [&](const char* name, bool red) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < 150) { QApplication::processEvents(); QThread::msleep(1); }
    check_alignment();
    const auto frame = preview->captureForDiagnostics();
    if (!check(frame && !frame->bgra_pixels.empty(), "native GPU frame")) return;
    check(frame->width == std::uint32_t(qRound(preview->width() * preview->devicePixelRatioF())) &&
        frame->height == std::uint32_t(qRound(preview->height() * preview->devicePixelRatioF())),
        "Viewer frame matches the latest physical size");
    const QImage image(frame->bgra_pixels.data(), frame->width, frame->height, frame->width * 4, QImage::Format_ARGB32);
    const auto center = image.pixelColor(image.width() / 2, image.height() / 2);
    check(red ? center.red() > 180 && center.green() < 100 : center.red() > 160 && std::abs(center.red() - center.green()) < 20,
        "rendered center contains the requested geometry/color");
    check(image.save(output + "/" + name), "save GPU preview");
  };
  capture("geometry.png", false);
  check(editor_.node_graphs.view_graph_node(ref, color.id).ok, "reconnect color Viewer"); sync_panels(); capture("color.png", true);
  timeline_->transport()->setExpanded(false); QApplication::processEvents(); timeline_->transport()->setExpanded(true);
  capture("reopened.png", true);
  // Native exposes can arrive repeatedly in one layout turn. They must share
  // one queued frame, rather than synchronously blocking layout for each one.
  const auto canvas_frames = canvas_->metrics().frames_presented;
  const auto viewer_frames = preview->metrics().frames_presented;
  for (int i = 0; i < 8; ++i) {
    QPaintEvent canvas_expose(canvas_->rect()), viewer_expose(preview->rect());
    QApplication::sendEvent(canvas_, &canvas_expose);
    QApplication::sendEvent(preview, &viewer_expose);
  }
  check(canvas_->metrics().frames_presented == canvas_frames &&
      preview->metrics().frames_presented == viewer_frames, "native expose bursts do not render inline");
  QElapsedTimer drain; drain.start();
  while (drain.elapsed() < 80) { QApplication::processEvents(); QThread::msleep(1); }
  check(canvas_->metrics().frames_presented > canvas_frames &&
      canvas_->metrics().frames_presented <= canvas_frames + 2 &&
      preview->metrics().frames_presented > viewer_frames &&
      preview->metrics().frames_presented <= viewer_frames + 2, "native expose bursts coalesce into bounded frames");
  if (QApplication::arguments().contains("--resize-damage")) {
#include "panel_resize_damage_smoke.inc"
  }
  auto& playback_cache = PlaybackCache::instance();
  const auto previous_cache_mode = playback_cache.preferences().mode;
  if (QApplication::arguments().contains("--resize-perf") ||
      QApplication::arguments().contains("--window-edge-perf"))
    playback_cache.set_mode(PlaybackCacheMode::full_frames);
  if (QApplication::arguments().contains("--window-edge-perf")) {
#include "window_resize_smoke.inc"
  }
  if (QApplication::arguments().contains("--resize-perf")) {
    auto* splitter = qobject_cast<QSplitter*>(preview->parentWidget()->parentWidget());
    if (!check(splitter != nullptr, "Viewer splitter")) { QApplication::exit(1); return; }
#ifdef __linux__
    check(!workspace_docks_->internalWinId() && !context_->internalWinId() &&
        !preview->parentWidget()->internalWinId(), "resize keeps the raster panel ancestry non-native");
#endif
    QJsonObject report;
    int native_widgets{};
    QJsonArray native_names;
    for (auto* widget : findChildren<QWidget*>()) if (widget->internalWinId()) {
      ++native_widgets;
      native_names.append(QStringLiteral("%1:%2:%3").arg(widget->metaObject()->className()).arg(widget->objectName()).arg(widget->isVisible()));
    }
    report.insert("native_widgets", native_widgets);
    report.insert("native_names", native_names);
    report.insert("playback_cache", "full_frames");
    const auto cpu_now = [] {
#ifdef __linux__
      timespec value{}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value);
      return value.tv_sec * 1000.0 + value.tv_nsec / 1e6;
#else
      return 0.0;
#endif
    };
    const auto measure = [&](const char* name, auto change) {
      const auto canvas_before = canvas_->metrics(), viewer_before = preview->metrics();
      const auto revision = editor_.session.document().mutation_revision();
      std::vector<double> samples;
      double change_ms{}, render_ms{}, present_ms{}, acquire_ms{}, flush_ms{};
      double change_cpu{}, events_cpu{};
      for (int i = 0; i < 48; ++i) {
        QElapsedTimer timer; timer.start();
        const auto before_change = cpu_now();
        change(i < 24 ? i : 47 - i);
        change_cpu += cpu_now() - before_change;
        change_ms += timer.nsecsElapsed() / 1e6;
        const auto canvas_frame = canvas_->metrics().frames_presented;
        const auto viewer_frame = preview->metrics().frames_presented;
        const auto before_events = cpu_now();
        QApplication::processEvents();
        events_cpu += cpu_now() - before_events;
        samples.push_back(timer.nsecsElapsed() / 1e6);
        check_alignment();
        const auto stages = [&](const auto& metrics, auto before) {
          if (metrics.frames_presented == before) return;
          const auto& stage = metrics.last_render_stages;
          render_ms += metrics.last_renderer_duration_ms;
          present_ms += stage.present_ms; flush_ms += stage.flush_ms;
          acquire_ms += (stage.acquire_image.end_ns - stage.acquire_image.begin_ns) / 1e6;
        };
        stages(canvas_->metrics(), canvas_frame); stages(preview->metrics(), viewer_frame);
      }
      QElapsedTimer settle; settle.start();
      while (settle.elapsed() < 180) { QApplication::processEvents(); QThread::msleep(1); }
      const auto canvas_after = canvas_->metrics(), viewer_after = preview->metrics();
      check(!canvas_after.rendering_stopped && !viewer_after.rendering_stopped,
          "both native presenters remain healthy while resizing");
      check(editor_.session.document().mutation_revision() == revision, "resizing preserves document intent");
      check(canvas_after.interactive_readbacks == canvas_before.interactive_readbacks &&
          viewer_after.interactive_readbacks == viewer_before.interactive_readbacks,
          "resizing stays on the GPU");
      std::sort(samples.begin(), samples.end());
      double total{}; for (const auto sample : samples) total += sample;
      report.insert(name, QJsonObject{
          {"samples", int(samples.size())}, {"total_ms", total},
          {"median_ms", samples[samples.size() / 2]}, {"p95_ms", samples[samples.size() * 95 / 100]},
          {"change_ms", change_ms}, {"render_ms", render_ms}, {"present_ms", present_ms},
          {"change_cpu_ms", change_cpu}, {"events_cpu_ms", events_cpu},
          {"acquire_ms", acquire_ms}, {"flush_ms", flush_ms},
          {"canvas_frames", qint64(canvas_after.frames_presented - canvas_before.frames_presented)},
          {"viewer_frames", qint64(viewer_after.frames_presented - viewer_before.frames_presented)},
          {"canvas_resizes", qint64(canvas_after.resize_commits - canvas_before.resize_commits)},
          {"viewer_resizes", qint64(viewer_after.resize_commits - viewer_before.resize_commits)}});
    };
    measure("viewer_splitter", [&](int step) { splitter->setSizes({800 - step * 4, 260 + step * 4}); });
    capture("resized-panel.png", true);
    measure("timeline", [&](int step) {
      workspace_.timeline_height = 440 + step * 4; apply_layout();
    });
    capture("resized-timeline.png", true);
    measure("window", [&](int step) { resize(1600 + step * 6, 900 + step * 4); });
    capture("resized-window.png", true);
    resize(2200, 1300);
    capture("enlarged-window.png", true);
    check(screen()->grabWindow(winId()).save(output + "/desktop.png"), "capture resized desktop");
    QFile results(output + "/resize.json");
    check(results.open(QIODevice::WriteOnly) &&
        results.write(QJsonDocument(report).toJson()) > 0, "write resize timings");
  }
  playback_cache.set_mode(previous_cache_mode);
  check(DocumentCodec::write_atomic(fixture, editor_.session.document()).ok, "save Viewer fixture");
  QApplication::exit(passed ? 0 : 1);
}

bool DesktopHarnessWindow::run_perspective_edit_smoke() {
  using namespace vecto::core;
  const auto check = [](bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
  };
  Uuid plane;
  const auto refresh_canvas = [&] { canvas_->submit_scene(); sync_panels(); QApplication::processEvents(); };
  const auto reset = [&] {
    canvas_->activate_move_tool(false);
    check(editor_.session.new_document().ok && editor_.perspective.create_perspective_grid().ok, "edit fixture rig");
    plane = editor_.session.document().children_of(*editor_.session.selection().primary)->front();
    check(editor_.perspective.set_drawing_plane(plane).ok, "edit fixture plane");
    auto snaps = canvas_->snap_preferences(); snaps.enabled = false; canvas_->set_snap_preferences(snaps);
    refresh_canvas();
  };
  const auto point = [&](Point source) {
    const auto mapping = perspective_plane_mapping(editor_.session.displayed_document(), plane);
    check(mapping.has_value(), "edit fixture projection");
    if (mapping->front_u_reversed) source.x = -source.x;
    return canvas_->view_point_for_world(*mapping->plane_to_world.map(source));
  };
  const auto pointer = [&](QEvent::Type type, QPointF position, Qt::MouseButton button,
                           Qt::MouseButtons held = Qt::NoButton) {
    QMouseEvent event(type, position, canvas_->mapToGlobal(position.toPoint()), button, held, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event); QApplication::processEvents();
  };
  const auto drag_view = [&](QPointF a, QPointF b) {
    pointer(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
    pointer(QEvent::MouseMove, (a+b)*.5, Qt::NoButton, Qt::LeftButton);
    pointer(QEvent::MouseMove, b, Qt::NoButton, Qt::LeftButton);
    pointer(QEvent::MouseButtonRelease, b, Qt::LeftButton);
  };
  const auto drag = [&](Point a, Point b) { drag_view(point(a), point(b)); };
  const auto rectangle = [&](Point a, Point b) {
    canvas_->activate_primitive_tool(NodeKind::rectangle); drag(a,b); canvas_->activate_move_tool(false);
    check(editor_.session.selection().primary && editor_.session.document().find_primitive(*editor_.session.selection().primary), "edit fixture rectangle");
    return *editor_.session.selection().primary;
  };
  try {
    reset(); canvas_->activate_pen_tool();
    for (Point p : {Point{40,-150}, Point{220,-150}}) {
      pointer(QEvent::MouseButtonPress, point(p), Qt::LeftButton, Qt::LeftButton);
      pointer(QEvent::MouseButtonRelease, point(p), Qt::LeftButton);
    }
    canvas_->activate_move_tool(false); const auto path_id = *editor_.session.selection().primary;
    const auto before = editor_.session.document().find_path(path_id)->contours.front().anchors.front().position;
    canvas_->activate_node_tool(); drag({40,-150},{55,-170});
    check(editor_.session.document().find_path(path_id)->contours.front().anchors.front().position != before,
        "native projected Node drag edits source anchor");
    canvas_->activate_stroke_width_tool(); drag({137.5,-160},{137.5,-130});
    const auto* strokes = editor_.session.document().appearance.appearance_entries({AppearanceOwnerKind::base,path_id});
    check(strokes && std::ranges::any_of(*strokes, [](const auto& entry) { return !entry.stroke_width_profile.empty(); }),
        "native projected Width drag edits source profile");

    reset(); const auto shape = rectangle({40,-220},{200,-80});
    canvas_->set_gradient_tool_type(FillMaterialType::linear_gradient); canvas_->activate_gradient_tool();
    drag({65,-190},{160,-110});
    const auto* fills = editor_.session.document().appearance.appearance_entries({AppearanceOwnerKind::base,shape});
    check(fills && std::ranges::any_of(*fills, [](const auto& entry) {
      return entry.kind == AppearanceEntryKind::fill && entry.material.type == FillMaterialType::linear_gradient;
    }), "native projected Gradient edits source appearance");
    canvas_->activate_move_tool(false); check(editor_.session.set_selection(shape).ok, "select transform source");
    editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box); refresh_canvas();
    const auto handle = canvas_->transform_handle_geometry(4);
    check(handle.has_value(), "projected transform handle");
    const auto transform_before = editor_.session.document().find_primitive(shape)->transform;
    drag_view(handle->center(), QPointF(handle->center()) + QPointF(24,18));
    check(editor_.session.document().find_primitive(shape)->transform != transform_before, "native projected resize edits source transform");
    canvas_->activate_corner_tool(); refresh_canvas();
    const auto* source = editor_.session.document().find_primitive(shape);
    const auto corner = make_rounded_rectangle_path(source->width,source->height,0).bounds;
    const Point local{corner.x,corner.y};
    const auto a = perspective_local_to_world(editor_.session.displayed_document(),shape,local);
    const auto b = perspective_local_to_world(editor_.session.displayed_document(),shape,{local.x+20,local.y+20});
    check(a && b, "projected corner points");
    drag_view(canvas_->view_point_for_world(*a),canvas_->view_point_for_world(*b));
    const auto* rounded = editor_.session.document().find_path(shape);
    check(rounded && std::ranges::any_of(rounded->contours.front().anchors, [](const auto& anchor) {
      return anchor.corner_radius.value_or(0)>0;
    }), "native projected Corner drag keeps editable rounded source");

    reset(); const auto left = rectangle({40,-220},{180,-100});
    const auto right = rectangle({120,-190},{260,-70});
    check(editor_.session.set_selection(left).ok && editor_.session.select(right,SelectionGesture::add).ok, "Shape Builder selection");
    canvas_->set_shape_builder_mode(ShapeBuilderMode::create); canvas_->activate_shape_builder_tool();
    check(canvas_->shape_builder_source_count()==2, "coplanar projected Shape Builder sources");
    drag({135,-150},{150,-135});
    check(canvas_->shape_builder_region_count()>0, "native Shape Builder paints a projected region");
    pointer(QEvent::MouseButtonPress, point({150,-135}), Qt::RightButton, Qt::RightButton);
    pointer(QEvent::MouseButtonRelease, point({150,-135}), Qt::RightButton);
    check(editor_.session.selection().primary && editor_.session.document().find_path(*editor_.session.selection().primary) &&
        editor_.session.document().parent_of(*editor_.session.selection().primary)==plane, "native Shape Builder commits flat source on plane");

    reset(); const auto blend_a = rectangle({40,-200},{100,-140});
    const auto blend_b = rectangle({240,-130},{300,-70});
    check(editor_.session.set_selection(blend_a).ok && editor_.session.select(blend_b,SelectionGesture::add).ok, "Blend selection");
    canvas_->activate_blend_tool();
    check(editor_.session.selection().primary && editor_.session.document().find_blend(*editor_.session.selection().primary) &&
        editor_.session.document().parent_of(*editor_.session.selection().primary)==plane, "Blend stays in its source plane");

    reset(); check(editor_.creation.create_node(NodeKind::point_cloud,CreationMode::normal).ok, "point cloud source");
    const auto cloud = *editor_.session.selection().primary;
    auto brush = canvas_->point_cloud_brush(); brush.mode = PointCloudBrushMode::place;
    canvas_->set_point_cloud_brush(brush); canvas_->activate_point_cloud_tool(); refresh_canvas();
    pointer(QEvent::MouseButtonPress, point({90,-150}), Qt::LeftButton, Qt::LeftButton);
    pointer(QEvent::MouseButtonRelease, point({90,-150}), Qt::LeftButton);
    check(!editor_.session.document().find_point_cloud(cloud)->points.empty(), "native point placement on plane");

    reset(); (void)rectangle({40,-220},{200,-80});
    canvas_->activate_knife_tool(); canvas_->set_knife_width(8); drag({110,-250},{110,-50});
    check(editor_.session.selection().primary && editor_.session.document().find_generate_modifier(*editor_.session.selection().primary) &&
        editor_.session.document().find_generate_modifier(*editor_.session.selection().primary)->kind==GenerateModifierKind::knife &&
        editor_.session.document().parent_of(*editor_.session.selection().primary)==plane, "native Knife preserves the projected source hierarchy");
    canvas_->activate_move_tool(false);
    qInfo("Linked Perspective Grid native editing checks passed"); return true;
  } catch (const std::exception& error) {
    qCritical("Linked Perspective Grid native editing: %s",error.what()); return false;
  }
}

bool DesktopHarnessWindow::run_perspective_grid_smoke() {
  using namespace vecto::core;
  const auto check = [](bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
  };
  try {
    check(editor_.perspective.create_perspective_grid().ok, "native grid creation");
    const auto grid = *editor_.session.selection().primary;
    const auto plane = editor_.session.document().children_of(grid)->front();
    check(editor_.perspective.set_drawing_plane(plane).ok, "native active plane");
    canvas_->submit_scene(); sync_panels(); QApplication::processEvents();
    const auto point = [&](Point source) {
      const auto map = perspective_plane_mapping(editor_.session.displayed_document(), plane);
      check(map.has_value(), "native plane mapping");
      if (map->front_u_reversed) source.x = -source.x;
      return canvas_->view_point_for_world(*map->plane_to_world.map(source));
    };
    const auto pointer = [&](QEvent::Type type, QPointF position, Qt::MouseButton button,
                             Qt::MouseButtons held = Qt::NoButton) {
      QMouseEvent event(type, position, canvas_->mapToGlobal(position.toPoint()), button, held, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event); QApplication::processEvents();
    };
    const auto drag = [&](Point a, Point b) {
      pointer(QEvent::MouseButtonPress, point(a), Qt::LeftButton, Qt::LeftButton);
      pointer(QEvent::MouseMove, point({(a.x+b.x)*.5, (a.y+b.y)*.5}), Qt::NoButton, Qt::LeftButton);
      pointer(QEvent::MouseMove, point(b), Qt::NoButton, Qt::LeftButton);
      pointer(QEvent::MouseButtonRelease, point(b), Qt::LeftButton);
    };
    std::vector<NodeKind> kinds{NodeKind::rectangle};
    for (unsigned kind = unsigned(NodeKind::circle); kind <= unsigned(NodeKind::grid); ++kind)
      kinds.push_back(static_cast<NodeKind>(kind));
    for (const auto kind : kinds) {
      canvas_->activate_primitive_tool(kind);
      drag({40,-180}, {135,-95});
      check(editor_.session.selection().primary && editor_.session.document().node_kind(*editor_.session.selection().primary) == kind &&
          editor_.session.document().parent_of(*editor_.session.selection().primary) == plane && !editor_.session.transaction_active(),
          "every native shape tool creates and commits on its plane");
    }
    for (const bool area : {false, true}) {
      canvas_->activate_text_tool();
      if (area) drag({40,-340}, {250,-240});
      else {
        pointer(QEvent::MouseButtonPress, point({40,-450}), Qt::LeftButton, Qt::LeftButton);
        pointer(QEvent::MouseButtonRelease, point({40,-450}), Qt::LeftButton);
      }
      check(editor_.session.text_edit().has_value(), "native point/area text starts editing");
      check(editor_.session.document().find_text(editor_.session.text_edit()->owner)->layout_mode ==
          (area ? vecto::core::TextLayoutMode::area : vecto::core::TextLayoutMode::point),
          "native text gesture creates the requested layout mode");
      auto& input = canvas_->text_editor_widget();
      QInputMethodEvent commit; commit.setCommitString(QStringLiteral("Facade text"));
      QApplication::sendEvent(&input, &commit); QApplication::processEvents();
      check(input.external_visuals() && !input.evaluated_glyphs().empty() &&
          !input.evaluated_carets().empty() && input.inputMethodQuery(Qt::ImCursorRectangle).toRectF().isValid(),
          "projected text shares native layout, Skia editing visuals and IME caret geometry");
      check(editor_.session.document().parent_of(editor_.session.text_edit()->owner) == plane, "text stays owned by drawing plane");
      canvas_->activate_move_tool();
    }
    canvas_->activate_pen_tool();
    for (const Point p : {Point{350,-210}, Point{470,-160}, Point{390,-80}}) {
      pointer(QEvent::MouseButtonPress, point(p), Qt::LeftButton, Qt::LeftButton);
      pointer(QEvent::MouseButtonRelease, point(p), Qt::LeftButton);
    }
    canvas_->activate_move_tool();
    check(editor_.session.selection().primary && editor_.session.document().find_path(*editor_.session.selection().primary) &&
        editor_.session.document().parent_of(*editor_.session.selection().primary) == plane, "native Pen plane destination");
    const auto pen_path = *editor_.session.selection().primary;
    canvas_->activate_artistic_text_tool();
    pointer(QEvent::MouseButtonPress, point({410,-185}), Qt::LeftButton, Qt::LeftButton);
    pointer(QEvent::MouseButtonRelease, point({410,-185}), Qt::LeftButton);
    check(editor_.session.text_edit().has_value(), "native Artistic Text acquires the projected source curve");
    QInputMethodEvent artistic_commit; artistic_commit.setCommitString(QStringLiteral("Street sign"));
    QApplication::sendEvent(&canvas_->text_editor_widget(), &artistic_commit);
    QApplication::processEvents();
    const auto* artistic = editor_.session.document().find_text(editor_.session.text_edit()->owner);
    if (!artistic || !artistic->path_binding || artistic->path_binding->path != pen_path ||
        editor_.session.document().parent_of(artistic->id) != plane || canvas_->text_editor_widget().evaluated_glyphs().empty())
      qWarning("Artistic binding=%s expected=%s glyphs=%zu parent=%d content=%s warning=%s",
          artistic && artistic->path_binding ? artistic->path_binding->path.text().c_str() : "none",
          pen_path.text().c_str(), canvas_->text_editor_widget().evaluated_glyphs().size(),
          artistic && editor_.session.document().parent_of(artistic->id) == plane,
          artistic ? artistic->content.c_str() : "none",
          editor_.evaluation.evaluation_warning() ? editor_.evaluation.evaluation_warning()->detail.c_str() : "none");
    check(artistic && artistic->path_binding && artistic->path_binding->path == pen_path &&
        editor_.session.document().parent_of(artistic->id) == plane &&
        !canvas_->text_editor_widget().evaluated_glyphs().empty(), "Artistic Text retains its live plane-local binding");
    canvas_->activate_move_tool();
    canvas_->activate_pencil_tool(); drag({180,-40}, {340,-60}); canvas_->activate_move_tool();
    check(editor_.session.selection().primary && editor_.session.document().find_path(*editor_.session.selection().primary) &&
        editor_.session.document().parent_of(*editor_.session.selection().primary) == plane, "native Pencil plane destination");
    QKeyEvent cycle(QEvent::KeyPress, Qt::Key_P, Qt::ControlModifier | Qt::AltModifier);
    QApplication::sendEvent(canvas_, &cycle);
    check(editor_.perspective.drawing_plane() != plane, "keyboard plane picker cycles without reparenting art");
    check(editor_.session.set_selection(grid).ok && editor_.properties.set_properties({{"perspective.vanishing.z", 900.0}}).ok,
        "native fixture remains linked to editable rig");
    canvas_->submit_scene(); sync_panels(); QApplication::processEvents();
    qInfo("Linked Perspective Grid native drawing checks passed");
    return run_perspective_snap_smoke(grid) && run_perspective_handles_smoke(grid) && run_perspective_edit_smoke();
  } catch (const std::exception& error) {
    qCritical("Linked Perspective Grid native check: %s", error.what()); return false;
  }
}

bool DesktopHarnessWindow::run_perspective_snap_smoke(const vecto::core::Uuid& grid) {
  using namespace vecto::core;
  const auto check = [](bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
  };
  const auto original_snaps = canvas_->snap_preferences();
  const auto original_size = editor_.perspective.perspective_grid_size();
  const auto original_plane = editor_.perspective.drawing_plane();
  const auto original_selection = editor_.session.selection().ordered;
  const auto redraw = [&] { sync_panels(); canvas_->submit_scene(); QApplication::processEvents(); };
  const auto restore = [&] {
    canvas_->set_snap_preferences(original_snaps);
    editor_.perspective.set_perspective_grid_size(original_size);
    QSettings().setValue(QStringLiteral("view/perspectiveGridSize"), original_size);
    (void)editor_.perspective.set_drawing_plane(original_plane); (void)editor_.session.set_selection(original_selection);
    canvas_->activate_move_tool(); redraw();
  };
  try {
    auto snaps = original_snaps;
    snaps.enabled = snaps.grid = true;
    snaps.points = snaps.curves = snaps.curve_midpoints = snaps.tangents = snaps.object_centers =
        snaps.object_bounds = snaps.object_spacing = snaps.padding = snaps.layout_guides = snaps.text_baselines = false;
    canvas_->set_snap_preferences(snaps);
    editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
    const auto planes = *editor_.session.document().children_of(grid);
    const auto pointer = [&](QEvent::Type type, QPointF position, Qt::MouseButton button, Qt::MouseButtons held) {
      QMouseEvent event(type, position, canvas_->mapToGlobal(position.toPoint()), button, held, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event); QApplication::processEvents();
    };
    const auto drag = [&](QPointF from, QPointF to) {
      pointer(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
      pointer(QEvent::MouseMove, (from + to) * .5, Qt::NoButton, Qt::LeftButton);
      pointer(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
      pointer(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    };
    const auto close_to = [](Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y) < 1e-5; };
    constexpr double cell = 71.25;
    for (const auto plane : {planes[0], planes[2]}) {
      check(editor_.perspective.set_drawing_plane(plane).ok, "choose perspective snap plane"); redraw();
      snap_control_->grid_size()->setValue(cell);
      check(editor_.perspective.perspective_grid_size() == cell && canvas_->snap_preferences().grid_size == original_snaps.grid_size,
          "snapping menu edits perspective cell spacing independently of the artboard grid");
      const auto mapping = perspective_plane_mapping(editor_.session.displayed_document(), plane);
      check(mapping.has_value(), "snapping plane mapping");
      const auto point = [&](Point source) {
        return canvas_->view_point_for_world(*mapping->plane_to_world.map(source));
      };
      const Point first{(plane == planes[0] ? -3 : 1) * cell, (plane == planes[0] ? -4 : 2) * cell};
      const Point last{first.x + 2 * cell, first.y + 2 * cell}, center{first.x + cell, first.y + cell};
      canvas_->activate_primitive_tool(NodeKind::rectangle);
      drag(point(first) + QPointF(2, 1), point(last) + QPointF(2, 1));
      check(editor_.session.selection().primary.has_value(), "snapped rectangle selection");
      const auto shape = *editor_.session.selection().primary;
      const auto source_point = [&](double x, double y) {
        const auto* rectangle = editor_.session.document().find_primitive(shape);
        check(rectangle && editor_.session.document().parent_of(shape) == plane, "snapped shape stays on its plane");
        const auto bounds = make_rounded_rectangle_path(rectangle->width, rectangle->height, 0).bounds;
        const auto world = perspective_local_to_world(editor_.session.document(), shape,
            {bounds.x + bounds.width * x, bounds.y + bounds.height * y});
        check(world.has_value(), "snapped shape projection");
        return *mapping->world_to_plane.map(*world);
      };
      check(close_to(source_point(0, 0), first) && close_to(source_point(1, 1), last),
          "native drawing snaps both corners to the visible perspective cell grid");
      canvas_->activate_move_tool();
      editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box); redraw();
      const Point moved{center.x + 2 * cell, center.y};
      drag(point(center), point(moved) + QPointF(2, 1));
      check(close_to(source_point(.5, .5), moved), "native move uses perspective cell spacing");
      check(editor_.session.undo().ok, "undo snapped move"); redraw();
      const auto handle = canvas_->transform_handle_geometry(4);
      check(handle.has_value(), "projected resize handle");
      const Point resized{last.x + cell, last.y + cell};
      drag(handle->center(), point(resized) + QPointF(2, 1));
      const auto minimum = source_point(0, 0), maximum = source_point(1, 1);
      if (!close_to(minimum, first) || !close_to(maximum, resized))
        qWarning("Snapped resize: (%g,%g)-(%g,%g), expected (%g,%g)-(%g,%g)",
            minimum.x, minimum.y, maximum.x, maximum.y, first.x, first.y, resized.x, resized.y);
      check(close_to(minimum, first) && close_to(maximum, resized),
          "native resize snaps to the perspective cell grid");
      check(editor_.session.undo().ok && editor_.session.undo().ok, "undo resize and snapped creation"); redraw();
    }
    restore();
    qInfo("Perspective grid drawing, move, resize and snapping-menu checks passed");
    return true;
  } catch (const std::exception& error) {
    restore(); qCritical("Perspective snapping check: %s", error.what()); return false;
  }
}

}  // namespace vecto_desktop
