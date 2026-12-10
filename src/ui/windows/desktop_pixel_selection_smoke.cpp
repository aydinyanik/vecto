#include "desktop_harness_window.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/mask_object.hpp"
#include <QElapsedTimer>
#include <QDir>
#include <QScreen>
#include <QScrollArea>

namespace vecto_desktop {
void DesktopHarnessWindow::run_pixel_selection_smoke() {
  using namespace vecto::core;
  bool passed = true;
  const auto check = [&](bool result, const char* message) {
    if (!result) { passed = false; std::fprintf(stderr, "Pixel Select: %s\n", message); }
  };
  const auto wait = [&](auto ready) {
    QElapsedTimer timer; timer.start();
    while (!ready() && timer.elapsed()<10000) QApplication::processEvents(QEventLoop::AllEvents,20);
    check(ready(), "async gesture completion");
  };
  const auto mouse = [](QWidget* widget, QEvent::Type type, QPointF point, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QMouseEvent event(type,point,widget->mapToGlobal(point.toPoint()),type==QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type==QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,mods);
    QApplication::sendEvent(widget,&event);
  };
  const auto click = [&](QWidget* widget, QPointF p) { mouse(widget,QEvent::MouseButtonPress,p); mouse(widget,QEvent::MouseButtonRelease,p); };
  const auto key = [&](int code, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QKeyEvent override(QEvent::ShortcutOverride,code,mods); QApplication::sendEvent(canvas_,&override);
    QKeyEvent press(QEvent::KeyPress,code,mods); QApplication::sendEvent(canvas_,&press);
    QKeyEvent release(QEvent::KeyRelease,code,mods); QApplication::sendEvent(canvas_,&release);
  };
  check(editor_.session.new_document().ok && editor_.paint_layers.create_paint_layer().ok,"create paint fixture");
  const auto id = *editor_.session.selection().primary;
  auto tile = std::make_shared<PaintTile>(PaintPixelFormat::rgba8);
  for (int y=20;y<90;++y) for (int x=20;x<90;++x) tile->set_rgba8(std::size_t(y)*kPaintTileSize+std::size_t(x),{255,80,0,255});
  check(editor_.session.begin_transaction("Fixture").ok && editor_.paint_layers.stream_paint_layer_tiles(id,{{{0,0},tile}}).ok && editor_.session.commit_transaction().ok,"paint fixture tiles");
  sync_panels(); canvas_->frame_selected(4); canvas_->submit_scene();
  click(tool_rail_->pixel_select_tool(),tool_rail_->pixel_select_tool()->rect().center());
  check(canvas_->pixel_selection_tool_active() && tool_rail_->pixel_select_tool()->isChecked() && pixel_selection_context_->isVisible(),"rail activates production context");
  auto* mode = pixel_selection_context_->findChild<QWidget*>(QStringLiteral("PixelSelectionModes"));
  const auto mode_buttons = mode ? mode->findChildren<QPushButton*>() : QList<QPushButton*>{};
  check(mode_buttons.size()==8,"eight selection mode buttons");
  if (mode_buttons.size()!=8) { QApplication::exit(1); return; }
  const auto set_mode = [&](PixelSelectionShape shape) {
    auto* button = mode_buttons[static_cast<int>(shape)];
    click(button,button->rect().center());
    check(button->isChecked() && canvas_->pixel_selection_options().shape==shape,"mode button selects its mode");
  };
  QApplication::processEvents(QEventLoop::AllEvents);
  auto* context_scroll=qobject_cast<QScrollArea*>(pixel_selection_context_);
  for (auto* control : {static_cast<QWidget*>(mode), pixel_selection_context_->findChild<QWidget*>(QStringLiteral("PixelSelectionTransform"))}) {
    const auto top=control->mapTo(context_scroll->viewport(),QPoint{}).y();
    check(top>=0 && top+control->height()<=context_scroll->viewport()->height(),"selection controls fit the context strip vertically");
  }
  const auto source = *editor_.session.document().raster.find_paint_layer(id);
  const auto map = compose(*editor_.session.displayed_document().world_matrix(id),{1/source.density,0,0,1/source.density,0,0});
  const auto point = [&](Point p) { return canvas_->view_point_for_world(transform_point(map,p)); };
  auto history = editor_.session.undo_size();
  mouse(canvas_,QEvent::MouseButtonPress,point({24,24}));
  mouse(canvas_,QEvent::MouseMove,point({70,70}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({70,70}));
  wait([&] { return editor_.session.undo_size()>history; });
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(40,40)>200,"rectangle mouse gesture creates mask");
  const auto original_mask = editor_.paint_layers.pixel_selection_state().mask;
  const auto before = editor_.session.document();
  key(Qt::Key_T,Qt::ControlModifier);
  check(canvas_->pixel_transform_active() && editor_.session.transaction_active(),"Ctrl+T starts pixel transform");
  mouse(canvas_,QEvent::MouseButtonPress,point({45,45}));
  mouse(canvas_,QEvent::MouseMove,point({145,45}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({145,45}));
  key(Qt::Key_Escape);
  check(!canvas_->pixel_transform_active() && editor_.session.document()==before && editor_.paint_layers.pixel_selection_state().mask==original_mask,"Escape cancels pending worker and pixel edit");
  key(Qt::Key_T,Qt::ControlModifier);
  mouse(canvas_,QEvent::MouseButtonPress,point({45,45}));
  mouse(canvas_,QEvent::MouseMove,point({145,45}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({145,45}));
  key(Qt::Key_Return);
  wait([&] { return !editor_.session.transaction_active(); });
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(140,40)>200,"Enter commits final transformed mask");
  check(editor_.session.document()!=before,"pixel transform changes native pixels");
  key(Qt::Key_Z,Qt::ControlModifier);
  check(editor_.session.document()==before && editor_.paint_layers.pixel_selection_state().mask==original_mask,"production undo restores pixels and mask atomically");
  click(tool_rail_->move_tool(),tool_rail_->move_tool()->rect().center());
  check(canvas_->pixel_move_active() && !canvas_->pixel_selection_tool_active() && editor_.paint_layers.pixel_selection_state().mask==original_mask,
      "existing Move tool retains the pixel selection");
  mouse(canvas_,QEvent::MouseButtonPress,point({45,45}));
  mouse(canvas_,QEvent::MouseMove,point({75,45}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({75,45}));
  wait([&] { return !editor_.session.transaction_active(); });
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(80,40)>200 && editor_.session.document()!=before,
      "Move tool drag moves selected pixels and commits on release");
  mouse(canvas_,QEvent::MouseButtonPress,point({75,45}));
  mouse(canvas_,QEvent::MouseMove,point({45,45}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({45,45}));
  wait([&] { return !editor_.session.transaction_active(); });
  const auto& moved_back=editor_.session.document().raster.find_paint_layer(id)->tiles;
  check(moved_back.contains({0,0}) && moved_back.at({0,0})->pixel(std::size_t(40)*kPaintTileSize+80)[3]>.9F,
      "a second move restores the pixels the first move covered");
  key(Qt::Key_Z,Qt::ControlModifier);
  key(Qt::Key_Z,Qt::ControlModifier);
  mouse(canvas_,QEvent::MouseButtonPress,point({45,45}),Qt::AltModifier);
  mouse(canvas_,QEvent::MouseMove,point({145,45}),Qt::AltModifier);
  mouse(canvas_,QEvent::MouseButtonRelease,point({145,45}),Qt::AltModifier);
  wait([&] { return !editor_.session.transaction_active(); });
  mouse(canvas_,QEvent::MouseButtonPress,point({145,45}));
  mouse(canvas_,QEvent::MouseMove,point({185,45}));
  wait([&] { const auto* layer=editor_.session.document().raster.find_paint_layer(id); return layer && layer->floating; });
  const auto& dragged_copy=editor_.session.document().raster.find_paint_layer(id)->tiles;
  check(dragged_copy.contains({0,0}) && dragged_copy.at({0,0})->pixel(std::size_t(40)*kPaintTileSize+140)[3]<.1F &&
      dragged_copy.at({0,0})->pixel(std::size_t(40)*kPaintTileSize+40)[3]>.9F,
      "dragging a duplicate again lifts it off its previous position");
  mouse(canvas_,QEvent::MouseButtonRelease,point({185,45}));
  wait([&] { return !editor_.session.transaction_active(); });
  mouse(canvas_,QEvent::MouseButtonPress,point({185,45}),Qt::AltModifier);
  mouse(canvas_,QEvent::MouseMove,point({215,45}),Qt::AltModifier);
  wait([&] { const auto* layer=editor_.session.document().raster.find_paint_layer(id); return layer && layer->floating; });
  const auto* stamping=editor_.session.document().raster.find_paint_layer(id);
  check(std::abs(stamping->floating->matrix.tx-170)<.5 && stamping->tiles.at({0,0})->pixel(std::size_t(40)*kPaintTileSize+180)[3]>.9F,
      "Alt-dragging a floating copy stamps it and floats the originally selected pixels");
  mouse(canvas_,QEvent::MouseButtonRelease,point({215,45}),Qt::AltModifier);
  wait([&] { return !editor_.session.transaction_active(); });
  key(Qt::Key_Z,Qt::ControlModifier);
  key(Qt::Key_Z,Qt::ControlModifier);
  key(Qt::Key_Z,Qt::ControlModifier);
  mouse(canvas_,QEvent::MouseButtonPress,point({70,70}));
  mouse(canvas_,QEvent::MouseMove,point({90,90}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({90,90}));
  wait([&] { return !editor_.session.transaction_active(); });
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->bounds().width>original_mask.bounds().width,
      "Move tool selection handle scales selected pixels");
  key(Qt::Key_Z,Qt::ControlModifier);
  click(tool_rail_->paint_brush_tool(),tool_rail_->paint_brush_tool()->rect().center());
  check(editor_.paint_layers.pixel_selection_state().mask==original_mask && editor_.paint_layers.pixel_selection_state().active,"brush switch retains selection");
  click(tool_rail_->pixel_select_tool(),tool_rail_->pixel_select_tool()->rect().center());
  key(Qt::Key_D,Qt::ControlModifier);
  check(!editor_.paint_layers.pixel_selection_for(id),"Ctrl+D deselects pixels without changing layer selection");
  key(Qt::Key_D,Qt::ControlModifier|Qt::ShiftModifier);
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.session.selection().primary==id,"reselect preserves layer");
  set_mode(PixelSelectionShape::polygon);
  click(canvas_,point({24,24})); click(canvas_,point({80,24})); click(canvas_,point({80,80}));
  history=editor_.session.undo_size();
  QTimer popup_guard; popup_guard.setSingleShot(true);
  connect(&popup_guard,&QTimer::timeout,this,[&] {
    if (auto* popup=QApplication::activePopupWidget()) { check(false,"polygon right-click must commit without a menu"); popup->close(); }
  });
  popup_guard.start(250);
  const auto end=point({80,80});
  QMouseEvent right(QEvent::MouseButtonPress,end,canvas_->mapToGlobal(end.toPoint()),Qt::RightButton,Qt::RightButton,Qt::NoModifier);
  QApplication::sendEvent(canvas_,&right); popup_guard.stop();
  wait([&] { return editor_.session.undo_size()>history; });
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(70,35)>200,"right-click commits polygon vertices");
  const auto committed_polygon=editor_.paint_layers.pixel_selection_state().mask;
  click(canvas_,point({40,40})); click(canvas_,point({60,40})); key(Qt::Key_Escape);
  check(editor_.paint_layers.pixel_selection_state().mask==committed_polygon,"Escape cancels an unfinished polygon");
  set_mode(PixelSelectionShape::color);
  history = editor_.session.undo_size();
  QElapsedTimer selection_timer; selection_timer.start();
  click(canvas_,point({45,45}));
  wait([&] { return editor_.session.undo_size()>history; });
  const double color_ms=selection_timer.nsecsElapsed()/1e6;
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(80,80)>128 && editor_.paint_layers.pixel_selection_for(id)->at(120,120)==0,"Color Select follows native paint region");
  // Live retune: Tolerance right after the click reruns that selection in place.
  const auto clicked=editor_.paint_layers.pixel_selection_state().mask;
  const auto steps=editor_.session.undo_size();
  auto retuned=canvas_->pixel_selection_options();
  retuned.tolerance=1.0;
  canvas_->set_pixel_selection_options(retuned);
  wait([&] { return !(editor_.paint_layers.pixel_selection_state().mask==clicked) && !canvas_->pixel_selection_job_busy(); });
  check(editor_.session.undo_size()==steps && editor_.paint_layers.pixel_selection_for(id) &&
        editor_.paint_layers.pixel_selection_for(id)->at(120,120)>128,"a Tolerance change retunes the last Color Select in place");
  retuned.tolerance=.12;
  canvas_->set_pixel_selection_options(retuned);
  wait([&] { return editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(120,120)==0 &&
                    !canvas_->pixel_selection_job_busy(); });
  check(editor_.session.undo_size()==steps,"retuning back keeps one undo step");
  set_mode(PixelSelectionShape::paint);
  key(Qt::Key_D,Qt::ControlModifier);
  history=editor_.session.undo_size();
  selection_timer.restart();
  mouse(canvas_,QEvent::MouseButtonPress,point({45,45}));
  mouse(canvas_,QEvent::MouseMove,point({55,55}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({55,55}));
  wait([&] { return editor_.session.undo_size()>history; });
  const double paint_ms=selection_timer.nsecsElapsed()/1e6;
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(75,75)>128,"Quick Select grows from a drag");
  // Object Select: hovering previews, a click shows the object until Enter applies it.
  set_mode(PixelSelectionShape::object);
  key(Qt::Key_D,Qt::ControlModifier);
  history=editor_.session.undo_size();
  mouse(canvas_,QEvent::MouseMove,point({50,50}));
  click(canvas_,point({50,50}));
  wait([&] { return canvas_->pixel_selection_preview_ready(); });
  check(editor_.session.undo_size()==history,"an Object click waits for Enter while it can be refined");
  key(Qt::Key_Return);
  wait([&] { return editor_.session.undo_size()>history; });
  const auto* object=editor_.paint_layers.pixel_selection_for(id);
  check(object && object->at(55,55)>128 && object->at(150,150)==0,"Object Select selects the painted square");
  // Select Subject from the bar's command path. The fixture's square lies in the
  // artboard's border band, which the color fallback treats as background, so
  // only completion is checked here; core tests cover the subject itself.
  key(Qt::Key_D,Qt::ControlModifier);
  canvas_->pixel_selection_command(QStringLiteral("subject"));
  check(canvas_->pixel_selection_job_busy(),"Select Subject runs in the background");
  wait([&] { return !canvas_->pixel_selection_job_busy() && !canvas_->pixel_selection_preview_ready(); });
  // Magnetic Lasso: click, move around the square's edges and close with Enter.
  set_mode(PixelSelectionShape::magnetic);
  key(Qt::Key_D,Qt::ControlModifier);
  history=editor_.session.undo_size();
  click(canvas_,point({21,21}));
  for (const Point corner : {Point{88,21},Point{88,88},Point{21,88}}) {
    mouse(canvas_,QEvent::MouseMove,point(corner));
    wait([&] { return !canvas_->pixel_selection_job_busy(); });
    click(canvas_,point(corner));
  }
  key(Qt::Key_Return);
  wait([&] { return editor_.session.undo_size()>history; });
  check(editor_.paint_layers.pixel_selection_for(id) && editor_.paint_layers.pixel_selection_for(id)->at(55,55)>128 &&
        editor_.paint_layers.pixel_selection_for(id)->at(5,55)==0,"Magnetic Lasso closes around the square");
  // Refine Edge: an inline session solves the edge band on the GPU, the brush
  // extends it, and Apply with Output Mask adds a Paint Field masking the layer.
  {
    history = editor_.session.undo_size();
    const auto before = *editor_.paint_layers.pixel_selection_for(id);
    check(canvas_->begin_refine_edge() && canvas_->refine_edge_active(), "Refine Edge starts on the selection");
    wait([&] { return canvas_->pixel_selection_preview_ready() && !canvas_->refine_edge_busy(); });
    mouse(canvas_, QEvent::MouseButtonPress, point({88, 40}));
    mouse(canvas_, QEvent::MouseMove, point({88, 70}));
    mouse(canvas_, QEvent::MouseButtonRelease, point({88, 70}));
    wait([&] { return !canvas_->refine_edge_busy(); });
    canvas_->set_refine_edge_output(RefineEdgeOutput::mask);
    key(Qt::Key_Return);
    wait([&] { return editor_.session.undo_size() > history; });
    check(!canvas_->refine_edge_active(), "Apply ends Refine Edge");
    const auto& document = editor_.session.document();
    const auto* children = document.children_of(id);
    const auto* mask = children && !children->empty() ? document.masks.find(children->back()) : nullptr;
    const auto* field = mask && mask->source ? document.find_field(*mask->source) : nullptr;
    check(field && field->kind == FieldKind::paint && !field->paint_grid.empty(), "Refine Edge outputs a Mask with a Paint Field");
    check(editor_.paint_layers.pixel_selection_for(id) && *editor_.paint_layers.pixel_selection_for(id) == before,
          "a Mask output leaves the selection unchanged");
    // A canceled session changes nothing.
    history = editor_.session.undo_size();
    check(canvas_->begin_refine_edge(), "Refine Edge restarts");
    key(Qt::Key_Escape);
    check(!canvas_->refine_edge_active() && editor_.session.undo_size() == history, "Esc cancels Refine Edge");
  }
  set_mode(PixelSelectionShape::ellipse);
  canvas_->fit_canvas();
  history=editor_.session.undo_size();
  selection_timer.restart();
  mouse(canvas_,QEvent::MouseButtonPress,point({20,20}));
  mouse(canvas_,QEvent::MouseMove,point({2420,1820}));
  mouse(canvas_,QEvent::MouseButtonRelease,point({2420,1820}));
  wait([&] { return editor_.session.undo_size()>history; });
  const double ellipse_ms=selection_timer.nsecsElapsed()/1e6;
  const auto readbacks=canvas_->metrics().interactive_readbacks;
  std::vector<double> frames;
  QElapsedTimer timer; timer.start();
  auto frame=canvas_->metrics().frames_presented;
  while (frames.size()<24 && timer.elapsed()<5000) {
    QApplication::processEvents(QEventLoop::AllEvents,20);
    const auto metrics=canvas_->metrics();
    if (metrics.frames_presented!=frame) { frame=metrics.frames_presented; frames.push_back(metrics.last_renderer_duration_ms); }
  }
  check(frames.size()==24 && !canvas_->metrics().rendering_stopped,"curved marching ants keep presenting frames");
  check(canvas_->metrics().interactive_readbacks==readbacks,"selection animation uses no interactive GPU readbacks");
  std::sort(frames.begin(),frames.end());
  const QString output=QStringLiteral("out/validation/pixel-selection");
  check(QDir().mkpath(output),"create focused UI evidence folder");
  check(screen()->grabWindow(winId()).save(output+QStringLiteral("/ellipse-desktop.png")),"capture curved selection in production renderer");
  QFile timings(output+QStringLiteral("/timings.json"));
  check(timings.open(QIODevice::WriteOnly),"open focused selection timings");
  timings.write(QJsonDocument(QJsonObject{{"frames",int(frames.size())},{"renderer_median_ms",frames.empty()?0:frames[frames.size()/2]},
      {"renderer_max_ms",frames.empty()?0:frames.back()},{"interactive_readbacks",qint64(canvas_->metrics().interactive_readbacks-readbacks)},
      {"color_selection_ms",color_ms},{"paint_selection_ms",paint_ms},{"ellipse_selection_ms",ellipse_ms},
      {"ellipse_native_width",2400},{"ellipse_native_height",1800},{"passed",passed}}).toJson());

  // A pen click wobbles a few screen pixels: inside the click tolerance, Shift
  // keeps the selection and a plain wobble deselects instead of selecting pixels.
  const auto wobble = [&](Qt::KeyboardModifiers mods) {
    const QPointF start = point({1220, 920});
    const QPointF end = start + QPointF{3, 3};
    mouse(canvas_, QEvent::MouseButtonPress, start, mods);
    mouse(canvas_, QEvent::MouseMove, end, mods);
    mouse(canvas_, QEvent::MouseButtonRelease, end, mods);
  };
  const auto selected_center = [&] {
    const auto* mask = editor_.paint_layers.pixel_selection_for(id);
    return mask && mask->at(1220, 920) > 128;
  };
  history = editor_.session.undo_size();
  wobble(Qt::ShiftModifier);
  QApplication::processEvents(QEventLoop::AllEvents, 100);
  check(selected_center() && editor_.session.undo_size() == history, "Shift wobble inside click tolerance keeps selection");
  wobble(Qt::NoModifier);
  wait([&] { return !selected_center(); });
  check(!selected_center(), "wobble inside click tolerance deselects");

  // Combine rules: Shift held at the press only chooses Add, so the rectangle
  // stays free; Shift pressed after the drag started constrains it to a square.
  set_mode(PixelSelectionShape::rectangle);
  const auto selected = [&](Point p) {
    const auto* mask = editor_.paint_layers.pixel_selection_for(id);
    return mask && mask->at(int(p.x), int(p.y)) > 128;
  };
  const auto marquee = [&](Point from, Point to, Qt::KeyboardModifiers press_mods, Qt::KeyboardModifiers drag_mods) {
    history = editor_.session.undo_size();
    mouse(canvas_, QEvent::MouseButtonPress, point(from), press_mods);
    mouse(canvas_, QEvent::MouseMove, point(to), drag_mods);
    mouse(canvas_, QEvent::MouseButtonRelease, point(to), drag_mods);
    wait([&] { return editor_.session.undo_size() > history; });
  };
  marquee({100, 100}, {300, 150}, Qt::NoModifier, Qt::NoModifier);
  marquee({100, 400}, {300, 450}, Qt::ShiftModifier, Qt::ShiftModifier);
  check(selected({200, 120}) && selected({200, 420}) && !selected({200, 550}),
      "Shift held from the press adds without constraining to a square");
  marquee({1000, 100}, {1200, 150}, Qt::NoModifier, Qt::ShiftModifier);
  check(!selected({200, 120}) && selected({1100, 250}), "Shift pressed mid-drag constrains to a square");
  std::fprintf(stdout,"Pixel selection UI: %s\n",passed ? "pass" : "fail"); std::fflush(stdout);
  if (!passed || !QApplication::arguments().contains(QStringLiteral("--keep-open"))) QApplication::exit(passed ? 0 : 1);
}
} // namespace vecto_desktop
