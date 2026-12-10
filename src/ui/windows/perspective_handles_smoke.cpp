#include "desktop_harness_window.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto_desktop {

bool DesktopHarnessWindow::run_perspective_handles_smoke(const vecto::core::Uuid& grid) {
  using namespace vecto::core;
  const auto check = [](bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
  };
  std::vector<vecto::renderer::CanvasOverlay::PerspectiveHandle> handles;
  std::vector<vecto::renderer::CanvasOverlay::PerspectiveLine> guides;
  const auto original_extent = editor_.perspective.perspective_guide_extent();
  const auto original_height = editor_.perspective.perspective_guide_height();
  const auto original_grid_size = editor_.perspective.perspective_grid_size();
  try {
    canvas_->motion_path_present_observer = [&](auto, const auto& overlay) {
      handles = overlay.perspective_handles; guides = overlay.perspective_guides;
    };
    editor_.perspective.set_perspective_grid_size(24);
    editor_.perspective.set_perspective_guide_extent(480);
    const auto redraw = [&] { sync_panels(); canvas_->submit_scene(); QApplication::processEvents(); };
    const auto artwork = editor_.session.document().paths().back().id;
    const auto artwork_transform = *editor_.session.document().transform_of(artwork);
    check(editor_.session.set_selection(artwork).ok, "select artwork on the grid");
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
    editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box); redraw();
    auto* mode = canvas_->canvas_mode_control();
    check(editor_.tools.widget_mode() == CanvasWidgetMode::transform_box && handles.empty(),
        "Shape mode hides the active grid handles");
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::transform); redraw();
    check(handles.empty(), "Transform mode hides the active grid handles");
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
    check(editor_.session.set_selection(std::nullopt).ok, "clear artwork selection"); redraw();
    check(handles.empty(), "Shape mode hides grid handles with no selection");
    check(editor_.session.set_selection(artwork).ok, "restore artwork selection"); redraw();
    const auto enter_handles = [&] {
      QKeyEvent event(QEvent::KeyPress, Qt::Key_2, Qt::NoModifier);
      QApplication::sendEvent(mode, &event); redraw();
    };
    enter_handles();
    check(editor_.tools.widget_mode() == CanvasWidgetMode::parameter_widgets && handles.size() == 8,
        "choosing Handles exposes the active grid controls");
    check(!handles[0].diamond && !handles[1].diamond && handles[3].diamond && handles[5].diamond,
        "origin/vanishing circles and horizon/extent diamonds reach the renderer");
    for (const auto color : {Color{217, 217, 179, 90}, Color{179, 217, 217, 90}, Color{217, 179, 217, 90}})
      check(std::ranges::any_of(guides, [&](const auto& line) {
        return line.color.red == color.red && line.color.green == color.green && line.color.blue == color.blue;
      }), "all three plane guides use pastel axis blends");
    const Color left_color{217, 217, 179, 90};
    check(std::ranges::count_if(guides, [&](const auto& line) {
      return line.color.red == left_color.red && line.color.green == left_color.green &&
          line.color.blue == left_color.blue && std::abs(line.first.x - line.second.x) < 1e-7;
    }) > 2, "the left plane includes interior vertical grid lines, not only its boundary");
    const auto bounds = [&] {
      check(!guides.empty(), "grid guides are visible");
      double left = guides.front().first.x, right = left, top = guides.front().first.y, bottom = top;
      for (const auto& line : guides) for (const auto point : {line.first, line.second}) {
        left = std::min(left, point.x); right = std::max(right, point.x);
        top = std::min(top, point.y); bottom = std::max(bottom, point.y);
      }
      return Rect{left, top, right - left, bottom - top};
    };
    const auto footprint = bounds(); const auto guide_count = guides.size();
    const auto handle_positions = handles;
    editor_.perspective.set_perspective_grid_size(71); redraw();
    check(guides.size() != guide_count && bounds() == footprint && handles == handle_positions,
        "cell size changes grid density while keeping coverage and projection handles fixed");
    editor_.perspective.set_perspective_guide_extent(100000); redraw();
    check(handles[5].world == handle_positions[5].world && std::abs(bounds().y - footprint.y) < 1e-7 &&
        editor_.perspective.perspective_guide_height() == original_height,
        "large guide extents leave the top and the upper wall corners bounded at the same height");
    editor_.perspective.set_perspective_guide_extent(original_extent);
    editor_.perspective.set_perspective_grid_size(original_grid_size); redraw();
    auto* button = static_cast<QToolButton*>(canvas_->perspective_plane_control());
    check(button->isVisible() && button->parentWidget() == mode->parentWidget() &&
        button->geometry().left() - mode->geometry().right() >= 16,
        "drawing plane chooser occupies the quick toolbar with spacing");
    const bool boolean_enabled = context_->boolean_menu_button()->isEnabled();
    button->setEnabled(false); context_->boolean_menu_button()->setEnabled(false);
    const auto plane_chrome = button->grab().toImage();
    const auto boolean_chrome = context_->boolean_menu_button()->grab().toImage();
    button->setEnabled(true); context_->boolean_menu_button()->setEnabled(boolean_enabled);
    for (const QPoint point : {QPoint(1, 1), QPoint(1, 14), QPoint(3, 14), QPoint(8, 2)}) {
      const auto sample = [&](const QImage& image) {
        return image.pixelColor(qRound(point.x() * image.devicePixelRatio()),
                                qRound(point.y() * image.devicePixelRatio()));
      };
      check(sample(plane_chrome) == sample(boolean_chrome),
          "drawing plane and Boolean dropdowns render the same toolbar chrome");
    }
    const auto plane = editor_.perspective.drawing_plane();
    bool menu_opened{};
    QTimer::singleShot(0, this, [&] {
      auto* menu = canvas_->findChild<QMenu*>(QStringLiteral("PerspectivePlanePicker"));
      menu_opened = menu && menu->isVisible();
      if (menu) { menu->actions().front()->trigger(); menu->close(); }
    });
    button->click();
    check(menu_opened && !editor_.perspective.drawing_plane() && button->text().contains("Artboard"),
        "toolbar opens the plane menu and refreshes its active target");
    check(editor_.perspective.set_drawing_plane(plane).ok, "restore active plane"); redraw();
    const auto base = *editor_.session.document().find_group(grid)->perspective;
    const auto pointer = [&](QEvent::Type type, QPointF position, Qt::MouseButton button,
                             Qt::MouseButtons held = Qt::NoButton, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
      QMouseEvent event(type, position, canvas_->mapToGlobal(position.toPoint()), button, held, modifiers);
      QApplication::sendEvent(canvas_, &event); QApplication::processEvents();
    };
    const auto location = [&](std::size_t index) {
      check(index < handles.size(), "perspective handle remains visible");
      return canvas_->view_point_for_world(handles[index].world);
    };
    const auto drag = [&](std::size_t index, QPointF delta) {
      const auto start = location(index);
      pointer(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
      check(editor_.session.transaction_active(), "handle begins a single transaction");
      check(editor_.tools.widget_mode() == CanvasWidgetMode::parameter_widgets,
          "targeting the rig preserves Handles mode");
      pointer(QEvent::MouseMove, start + delta, Qt::NoButton, Qt::LeftButton);
      pointer(QEvent::MouseButtonRelease, start + delta, Qt::LeftButton);
      check(!editor_.session.transaction_active(), "handle commits on release");
    };
    const auto undo = [&] {
      check(editor_.session.undo().ok && *editor_.session.document().find_group(grid)->perspective == base,
          "one Undo restores the complete rig gesture"); redraw();
    };
    drag(0, {22, 16});
    check(editor_.session.selection().primary == grid &&
        editor_.session.document().find_group(grid)->perspective->origin_x != base.origin_x &&
        *editor_.session.document().transform_of(artwork) == artwork_transform,
        "origin circle selects and edits the rig instead of transforming the selected artwork");
    undo();
    const auto grid_world = *editor_.session.document().world_matrix(grid);
    const auto origin_view = canvas_->view_point_for_world(transform_point(grid_world, {base.origin_x, base.origin_y}));
    const auto left_guides_visible = [&] {
      return std::ranges::any_of(guides, [&](const auto& line) {
        return line.color.red == left_color.red && line.color.green == left_color.green && line.color.blue == left_color.blue;
      });
    };
    for (const double x : {base.vanishing_x, base.vanishing_x - 200.0}) {
      const auto destination = canvas_->view_point_for_world(transform_point(grid_world, {x, base.origin_y}));
      drag(0, destination - origin_view); redraw();
      const auto& scene = editor_.frame.scene();
      check(std::abs(editor_.session.document().find_group(grid)->perspective->origin_x - x) < 1e-5 &&
          scene.stale_perspective_grids.empty() && !std::ranges::any_of(scene.items, &DrawItem::stale),
          "the center handle crosses its vanishing edge freely without stale geometry");
      check(!left_guides_visible() && handles.size() == 8,
          "the hidden side loses its grid while the rig handles remain usable");
      undo();
      check(left_guides_visible(), "returning the origin restores the hidden side's grid");
    }
    const auto view0 = canvas_->view_point_for_world({0, 0}), view1 = canvas_->view_point_for_world({1, 0});
    drag(1, {18, 0});
    check(std::abs(editor_.session.document().find_group(grid)->perspective->vanishing_x -
        base.vanishing_x - 18 / (view1.x() - view0.x())) < 1e-5,
        "offscreen vanishing proxy applies a delta without jumping to the viewport edge"); undo();
    drag(3, {0, 14});
    check(editor_.session.document().find_group(grid)->perspective->horizon != base.horizon,
        "horizon diamond moves the shared horizon"); undo();
    drag(5, {0, -20});
    check(editor_.perspective.perspective_guide_height() != original_height && editor_.perspective.perspective_guide_extent() == original_extent &&
        *editor_.session.document().find_group(grid)->perspective == base,
         "top diamond adjusts guide height independently of depth and authored Unit Scale");
    editor_.perspective.set_perspective_guide_height(original_height); redraw();
    check(editor_.session.set_selection(artwork).ok, "reset the rig with artwork selected"); enter_handles();
    bool reset_opened{};
    QTimer::singleShot(0, this, [&] {
      auto* menu = canvas_->findChild<QMenu*>(QStringLiteral("parameterHandleMenu"));
      auto* reset = menu ? menu->findChild<QAction*>(QStringLiteral("parameterHandleReset")) : nullptr;
      reset_opened = reset && reset->isEnabled();
      if (reset) reset->trigger();
      if (menu) menu->close();
    });
    const auto vanishing = location(2);
    pointer(QEvent::MouseButtonPress, vanishing, Qt::RightButton, Qt::RightButton);
    pointer(QEvent::MouseButtonRelease, vanishing, Qt::RightButton);
    check(reset_opened, "right-clicking a grid handle exposes its shared reset action");
    check(editor_.session.selection().primary == grid &&
        editor_.session.document().find_group(grid)->perspective->vanishing_z == PerspectiveIntent{}.vanishing_z &&
        *editor_.session.document().transform_of(artwork) == artwork_transform,
        "grid-handle context reset targets the rig rather than the selected artwork"); undo();
    drag(6, {-24, -8});
    check(editor_.perspective.perspective_guide_extent() != original_extent &&
        *editor_.session.document().find_group(grid)->perspective == base,
        "extent diamond changes guides without changing authored geometry");
    const auto committed_extent = editor_.perspective.perspective_guide_extent();
    const auto start = location(6);
    pointer(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    pointer(QEvent::MouseMove, start + QPointF(22, 8), Qt::NoButton, Qt::LeftButton);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &escape);
    pointer(QEvent::MouseButtonRelease, start, Qt::LeftButton);
    check(!editor_.session.transaction_active() && editor_.perspective.perspective_guide_extent() == committed_extent,
        "Escape restores the guide extent");
    editor_.perspective.set_perspective_guide_extent(original_extent); redraw();
    check(editor_.session.set_selection(artwork).ok, "key the grid with artwork selected"); enter_handles();
    const auto origin = location(0);
    pointer(QEvent::MouseButtonPress, origin, Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
    pointer(QEvent::MouseButtonRelease, origin, Qt::LeftButton, Qt::NoButton, Qt::AltModifier);
    drag(0, {20, 12});
    check(*editor_.session.document().find_group(grid)->perspective == base &&
        editor_.session.displayed_document().find_group(grid)->perspective->origin_x != base.origin_x,
        "Alt-click keys the compound handle and ordinary drags edit its sampled track");
    undo(); undo();
    check(editor_.timeline.set_auto_key(true).ok, "enable Auto Key for handle");
    check(editor_.session.set_selection(std::nullopt).ok, "Auto Key the active grid without a selection"); redraw();
    drag(2, {18, 0});
    check(*editor_.session.document().find_group(grid)->perspective == base &&
        editor_.session.displayed_document().find_group(grid)->perspective->vanishing_z != base.vanishing_z,
        "vanishing handle Auto Key preserves authored base intent");
    check(editor_.timeline.set_auto_key(false).ok, "restore Auto Key"); undo();
    canvas_->motion_path_present_observer = {};
    QSettings().setValue(QStringLiteral("view/perspectiveExtent"), original_extent);
    QSettings().setValue(QStringLiteral("view/perspectiveHeight"), original_height);
    qInfo("Perspective toolbar style, active-grid handles, drag and animation checks passed");
    return true;
  } catch (const std::exception& error) {
    canvas_->motion_path_present_observer = {};
    editor_.perspective.set_perspective_grid_size(original_grid_size);
    editor_.perspective.set_perspective_guide_extent(original_extent);
    editor_.perspective.set_perspective_guide_height(original_height);
    QSettings().setValue(QStringLiteral("view/perspectiveExtent"), original_extent);
    QSettings().setValue(QStringLiteral("view/perspectiveHeight"), original_height);
    qCritical("Perspective handle check: %s", error.what()); return false;
  }
}

void DesktopHarnessWindow::run_physics_connection_smoke(const QString& output) {
  using namespace vecto::core;
  resize(1920,1080);
  bool passed=editor_.creation.create_rectangle().ok&&editor_.physics.add_rigid_bodies().ok;
  const auto before=editor_.session.document();
  static_cast<PhysicsMenu*>(application_menus_->physics_menu())->refresh_context();
  auto* create=findChild<QAction*>("CreatePhysicsTarget Spring");
  if(!passed||!create||!create->isEnabled()){qWarning("PHY-010 target menu unavailable");QApplication::exit(2);return;}
  create->trigger();
  passed=editor_.session.document().physics.physics_constraints().size()==before.physics.physics_constraints().size()+1;
  passed=editor_.session.undo().ok&&editor_.session.document()==before&&passed;
  passed=editor_.session.redo().ok&&passed;
  if(!passed){qWarning("PHY-010 target menu/history failed");QApplication::exit(2);return;}
  const auto id=editor_.session.document().physics.physics_constraints().back().id;
  passed=editor_.session.set_selection({id},id).ok&&editor_.physics.edit_constraint_property("physics.target.x",120.0).ok&&
    editor_.physics.edit_constraint_property("physics.target.y",80.0).ok;
  if(!passed){qWarning("PHY-010 target animation setup failed");QApplication::exit(2);return;}
  const auto source=editor_.session.document();
  const auto target=source.physics.find_physics_constraint(id)->target.position;
  auto baseline=std::make_shared<Document>(source);auto undo=std::make_shared<std::size_t>(editor_.session.undo_size());
  canvas_->activate_move_tool();sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->physics_attributes_scroll());
  canvas_->enable_diagnostic_capture(true);canvas_->submit_scene();
  auto* timer=new QTimer(this);auto attempts=std::make_shared<int>(0);auto phase=std::make_shared<int>(0);
  connect(timer,&QTimer::timeout,this,[this,timer,attempts,phase,output,source,baseline,undo,id,target] {
    canvas_->submit_scene();++*attempts;
    if(editor_.frame.physics_pending()&&*attempts<150)return;
    if(editor_.frame.physics_pending()){timer->stop();qWarning("PHY-010 viewport solve timeout");QApplication::exit(2);return;}
    const auto& shown=editor_.session.displayed_document();
    const auto world=transform_point(affine_from(shown.owning_artboard(id)->transform),shown.physics.find_physics_constraint(id)->target.position);
    const auto start=canvas_->view_point_for_world(world),end=start+QPointF(71,43);
    const auto mouse=[&](QEvent::Type type,QPointF p,Qt::KeyboardModifiers modifiers=Qt::NoModifier) {
      QMouseEvent event(type,p,canvas_->mapToGlobal(p.toPoint()),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);
      QApplication::sendEvent(canvas_,&event);
    };
    const auto fail=[&](const char* message) {
      timer->stop();qWarning("PHY-010 spring target %s failed (phase=%d)",message,*phase);QApplication::exit(2);
    };
    if(*phase==0) {
      mouse(QEvent::MouseButtonPress,start,Qt::AltModifier);mouse(QEvent::MouseButtonRelease,start,Qt::AltModifier);
      bool ok=!editor_.session.transaction_active()&&editor_.session.undo_size()==*undo+1&&
        editor_.session.document().find_base_animation_track(id,"physics.target.x")&&editor_.session.document().find_base_animation_track(id,"physics.target.y");
      const auto keyed=editor_.session.document();
      ok=ok&&editor_.session.undo().ok&&editor_.session.document()==source&&editor_.session.redo().ok&&editor_.session.document()==keyed;
      if(!ok){fail("compound Alt-key and history");return;}
      *baseline=keyed;*undo=editor_.session.undo_size();
      if(!editor_.timeline.set_current_frame(10).ok){fail("active-key frame");return;}
    } else if(*phase==1||*phase==2) {
      mouse(QEvent::MouseButtonPress,start);const bool dragging=editor_.session.transaction_active();mouse(QEvent::MouseMove,end);
      const bool preview=editor_.session.document()!=*baseline&&editor_.session.document().physics.find_physics_constraint(id)->target.position==target;
      bool ok=preview;
      if(*phase==1) {
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(canvas_,&escape);
        mouse(QEvent::MouseButtonRelease,end);
        ok=editor_.session.document()==*baseline&&editor_.session.undo_size()==*undo&&ok;
      } else {
        mouse(QEvent::MouseButtonRelease,end);
        const auto dragged=editor_.session.document();
        ok=ok&&editor_.session.undo_size()==*undo+1&&editor_.session.undo().ok&&editor_.session.document()==*baseline&&
          editor_.session.redo().ok&&editor_.session.document()==dragged;
        *baseline=dragged;*undo=editor_.session.undo_size();
      }
      if(!ok||!dragging){fail(*phase==1?"drag cancellation":"active drag history");return;}
    } else if(*phase==3||*phase==4) {
      timer->stop();QElapsedTimer elapsed;elapsed.start();QTimer driver;driver.setInterval(5);bool invoked=false,feedback=false;
      connect(&driver,&QTimer::timeout,this,[&] {
        for(auto* menu:canvas_->findChildren<QMenu*>())if(menu->isVisible()) {
          if(menu->objectName()=="parameterHandleMenu") {
            auto* status=menu->findChild<QLabel*>("parameterHandleAnimationState");
            feedback=status&&status->text().startsWith("Spring Target")&&status->property("animationState").toString()=="key on current frame";
            auto* action=menu->findChild<QAction*>(*phase==3?"parameterHandleReset":"parameterHandleClearTrack");
            if(action&&action->isEnabled()) {
              invoked=true;driver.stop();menu->setActiveAction(action);
              QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(menu,&enter);return;
            }
          }
          if(elapsed.elapsed()>2000){driver.stop();menu->close();return;}
        }
      });
      driver.start();QMouseEvent press(QEvent::MouseButtonPress,start,canvas_->mapToGlobal(start.toPoint()),
        Qt::RightButton,Qt::RightButton,Qt::NoModifier);
      QApplication::sendEvent(canvas_,&press);driver.stop();
      QMouseEvent release(QEvent::MouseButtonRelease,start,canvas_->mapToGlobal(start.toPoint()),
        Qt::RightButton,Qt::NoButton,Qt::NoModifier);
      QApplication::sendEvent(canvas_,&release);QApplication::processEvents();
      const auto edited=editor_.session.document();
      if(!invoked){fail("context action invocation");return;}
      if(!feedback){fail("context current-key feedback");return;}
      if(editor_.session.undo_size()!=*undo+1){fail("context command history count");return;}
      if(*edited.physics.find_physics_constraint(id)!=*source.physics.find_physics_constraint(id)){fail("context authored-base preservation");return;}
      if(*phase==3&&editor_.session.displayed_document().physics.find_physics_constraint(id)->target.position!=PhysicsConstraintIntent{}.target.position) {
        fail("context immutable target default");return;
      }
      if(*phase==4&&(edited.find_base_animation_track(id,"physics.target.x")||edited.find_base_animation_track(id,"physics.target.y"))) {
        fail("context track removal");return;
      }
      if(!editor_.session.undo().ok||editor_.session.document()!=*baseline||!editor_.session.redo().ok||editor_.session.document()!=edited) {
        fail("context exact undo and redo");return;
      }
      if(*phase==4) {
        bool ok=editor_.timeline.add_or_update_key("physics.target.x").ok;
        const auto* track=editor_.session.document().find_base_animation_track(id,"physics.target.x");
        ok=ok&&track&&editor_.timeline.set_animation_track_enabled(track->id,false).ok&&editor_.timeline.set_auto_key(true).ok&&editor_.timeline.set_current_frame(20).ok;
        if(!ok){fail("mixed disabled and Auto Key fixture");return;}
      }
      *baseline=editor_.session.document();*undo=editor_.session.undo_size();timer->start(30);
    } else if(*phase==5) {
      mouse(QEvent::MouseButtonPress,start);mouse(QEvent::MouseMove,end);mouse(QEvent::MouseButtonRelease,end);
      const auto edited=editor_.session.document();const auto* track=edited.find_base_animation_track(id,"physics.target.x");
      bool ok=track&&!track->enabled&&*track==*baseline->find_base_animation_track(id,"physics.target.x")&&
        edited.physics.find_physics_constraint(id)->target.position.x!=target.x&&edited.physics.find_physics_constraint(id)->target.position.y==target.y&&
        edited.find_base_animation_track(id,"physics.target.y")&&editor_.session.undo_size()==*undo+1&&
        editor_.session.undo().ok&&editor_.session.document()==*baseline&&editor_.session.redo().ok&&editor_.session.document()==edited;
      if(!ok){fail("disabled-base and Auto Key drag history");return;}
      *baseline=edited;*undo=editor_.session.undo_size();(void)editor_.timeline.set_auto_key(false);
    } else {
      if(*attempts<10)return;
      timer->stop();sync_panels();
      if(auto* cap=findChild<QDoubleSpinBox*>("physics.target.cap"))attributes_panel_->physics_attributes_scroll()->ensureWidgetVisible(cap);
      bool gpu_saved=false;if(auto frame=canvas_->consume_diagnostic_frame()) {
        QImage gpu(frame->bgra_pixels.data(),int(frame->width),int(frame->height),int(frame->width*4),QImage::Format_ARGB32);
        gpu_saved=gpu.save(output+".gpu.png");
      }
      const bool ok=gpu_saved&&!canvas_->metrics().rendering_stopped&&editor_.session.document()==*baseline&&grab().save(output);
      canvas_->enable_diagnostic_capture(false);
      qInfo("PHY-010 native target key/menu, animation lifecycle and Ganesh capture: %s",ok?"passed":"failed");
      if(!QApplication::arguments().contains("--keep-open"))QApplication::exit(ok?0:2);
      return;
    }
    ++*phase;*attempts=0;
  });timer->start(30);
}

void DesktopHarnessWindow::run_playback_cache_stress(const QString& output) {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const bool quick = qEnvironmentVariableIsSet("VECTO_PLAYBACK_CACHE_QUICK");
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { passed = false; std::fprintf(stderr, "Playback cache: %s\n", message); }
    return ok;
  };
  const auto path = [&](const char* name) { return std::filesystem::path((output + "/" + name).toStdU16String()); };
  if (!check(editor_.session.open(path("baseline.vecto")).ok, "seed-12 baseline fixture") ||
      !check(editor_.session.document().timeline().playback_end == 599, "600-frame baseline range")) {
    QApplication::exit(1); return;
  }
  // Keep the normative source fixture intact; exercise effects in a separate variant.
  auto variant = editor_.session.document();
  const auto owner = variant.create_rectangle({960, 540});
  check(!variant.effects.add_effect(owner, EffectType::gaussian_blur).empty(), "live-effect branch");
  check(bool(variant.upsert_animation_key(owner, std::string(kTransformPositionX), 0, 900.0, AnimationInterpolation::linear)) &&
      bool(variant.upsert_animation_key(owner, std::string(kTransformPositionX), 599, 1100.0, AnimationInterpolation::linear)),
      "deterministic effect animation");
  if (!check(DocumentCodec::write_atomic(path("live-effects.vecto"), variant).ok &&
      editor_.session.open(path("live-effects.vecto")).ok, "live-effect fixture")) { QApplication::exit(1); return; }
  const auto authored = DocumentCodec::encode(editor_.session.document());
  resize(1920, 1080); apply_layout(); raise(); activateWindow(); sync_panels(); canvas_->fit_canvas();
  QApplication::processEvents();
  auto& cache = PlaybackCache::instance();
  QElapsedTimer budget_probe; budget_probe.start();
  while (!cache.metrics().gpu_memory_budget && budget_probe.elapsed() < 2000) { QApplication::processEvents(); QThread::msleep(1); }
  const auto automatic_budgets = cache.metrics();
  check(automatic_budgets.gpu_memory_budget != 0, "native GPU budget detected for Auto");
  const auto previous = cache.preferences();
  auto config = previous; config.ram_limit = 2ULL << 30; config.gpu_limit = 256ULL << 20;
  config.disk_enabled = true; config.locations = {{(output + "/disk").toStdString(), 4ULL << 30}};
  const auto configure = [&](const PlaybackCachePreferences& preferences) {
    struct Completion { std::atomic<bool> done{}; std::string error; };
    auto result = std::make_shared<Completion>();
    cache.enqueue([&, preferences, result] { result->error = cache.configure(preferences); result->done = true; }, true);
    while (!result->done) { QApplication::processEvents(); QThread::msleep(1); }
    return check(result->error.empty(), result->error.c_str());
  };
  if (!configure(config)) { QApplication::exit(1); return; }
  const auto p95 = [](std::vector<double> values) {
    if (values.empty()) return 0.0;
    std::ranges::sort(values); return values[std::min(values.size() - 1, std::size_t(std::ceil(values.size() * .95) - 1))];
  };
  std::vector<int> trace;
  for (int frame = 0; frame < (quick ? 12 : 600); ++frame) trace.push_back(frame);
  for (int repetition = 0; repetition < (quick ? 1 : 120); ++repetition)
    for (int frame : {0, 599, 150, 450, 300}) trace.push_back(frame);
  QJsonArray phases;
  const auto replay = [&](const char* label) {
    PlaybackForeground foreground;
    std::vector<double> evaluation, sampling, rendering, timeline, complete;
    const auto before = cache.metrics(); const auto draw_before = canvas_->metrics();
    const auto source_before = editor_.frame.metrics().source_path_evaluations;
    std::uint64_t ready{}, stale{};
    for (int frame : trace) {
      QElapsedTimer whole; whole.start();
      const auto generation = editor_.frame.metrics().scene_publications;
      check(editor_.timeline.set_current_frame(frame).ok, "trace sample");
      const double sample = whole.nsecsElapsed() / 1e6;
      const auto& metrics = editor_.frame.metrics();
      const double geometry = metrics.scene_publications != generation ? metrics.last_duration_ms : 0;
      evaluation.push_back(geometry); sampling.push_back(std::max(0.0, sample - geometry));
      if (editor_.frame.scene().items.empty() ||
          (editor_.evaluation.evaluation_warning() && editor_.evaluation.evaluation_warning()->stale_cache)) ++stale;
      QElapsedTimer ui; ui.start(); timeline_->transport()->refresh(); timeline.push_back(ui.nsecsElapsed() / 1e6);
      QElapsedTimer render; render.start(); canvas_->submit_scene(); rendering.push_back(render.nsecsElapsed() / 1e6);
      QApplication::processEvents(); complete.push_back(whole.nsecsElapsed() / 1e6);
      ready += cache.coverage(editor_.timeline.playback_context(), frame) == PlaybackCoverage::resident;
    }
    const auto after = cache.metrics(); const auto draw = canvas_->metrics();
    check(stale == 0, "no stale or empty scene");
    QJsonObject phase{{"mode", int(cache.preferences().mode)}, {"phase", label}, {"samples", int(trace.size())},
        {"sample_evaluate_p95_ms", p95(evaluation)}, {"sampling_bookkeeping_p95_ms", p95(sampling)},
        {"render_submit_p95_ms", p95(rendering)}, {"timeline_p95_ms", p95(timeline)},
        {"command_to_present_p95_ms", p95(complete)}, {"resident_presentations", double(ready)},
        {"scene_hits", double(after.scene_hits - before.scene_hits)}, {"frame_hits", double(after.frame_hits - before.frame_hits)},
        {"misses", double(after.misses - before.misses)}, {"scene_draw_calls", double(draw.scene_draw_calls - draw_before.scene_draw_calls)},
        {"source_path_evaluations", double(editor_.frame.metrics().source_path_evaluations - source_before)},
        {"evictions", double(after.evictions - before.evictions)}, {"disk_hits", double(after.disk_hits - before.disk_hits)},
        {"ram_bytes", double(after.ram)}, {"gpu_estimated_bytes", double(after.gpu)},
        {"readbacks_during_trace", double(after.readbacks - before.readbacks)}, {"stale_presentations", double(stale)}};
    phases.append(phase);
  };
  for (auto mode : {PlaybackCacheMode::off, PlaybackCacheMode::vectors_effects, PlaybackCacheMode::full_frames}) {
    cache.set_mode(mode); editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive);
    replay("cold"); replay("warm");
    check(externally_composed_native_widget(*this).save(output + QString("/mode-%1.png").arg(int(mode))), "native mode capture");
  }
  // Explicitly distinguish an oversubscribed pool from a display-resident set.
  // The quick trace fits this declared pool; the complete 600-frame trace may not.
  config.mode = PlaybackCacheMode::full_frames; config.gpu_limit = 1ULL << 30;
  if (!configure(config)) { QApplication::exit(1); return; }
  editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive);
  replay("larger-budget-cold"); replay("larger-budget-warm");
  // Retention and allocator growth are separate from the ledger's hard admission bounds.
  const auto memory_before = motion_path_private_bytes();
  const auto cache_before = cache.metrics();
  for (int repeat = 0; repeat < 10; ++repeat) replay("warm-stability");
  const auto memory_after = motion_path_private_bytes();
  const auto cache_after = cache.metrics();
  const auto session = editor_.timeline.playback_session();
  QElapsedTimer fill; fill.start();
  editor_.timeline.cache_playback_range(0, quick ? 11 : 599);
  while (session->building && fill.elapsed() < 120000) { QApplication::processEvents(); QThread::msleep(1); }
  const auto fill_ms = fill.nsecsElapsed() / 1e6;
  const auto filled_frames = session->completed.load(), requested_frames = session->requested.load();
  const bool fill_budget_limited = session->budget_limited;
  editor_.timeline.cancel_playback_caching();
  // Idle-only GPU readbacks, worker compression/I/O, then production prefetch on scrubs.
  QElapsedTimer idle; idle.start();
  while (idle.elapsed() < 3000) { QApplication::processEvents(); QThread::msleep(2); }
  replay("disk-enabled-prefetch");
  editor_.timeline.set_preview_range(0, quick ? 11 : 599); editor_.timeline.set_preview_playback(true);
  editor_.timeline.set_current_frame(0); editor_.timeline.set_loop_playback(true); editor_.timeline.set_playing(true); timeline_->transport()->refresh();
  const auto present_before = canvas_->metrics().frames_presented;
  QElapsedTimer clock; clock.start();
  while (clock.elapsed() < 10000) { QApplication::processEvents(); QThread::msleep(1); }
  const auto presented = canvas_->metrics().frames_presented - present_before;
  const auto clock_ms = clock.nsecsElapsed() / 1e6;
  QElapsedTimer pause; pause.start(); editor_.timeline.set_playing(false); timeline_->transport()->refresh(); canvas_->submit_scene();
  const auto pause_ms = pause.nsecsElapsed() / 1e6;
  check(editor_.frame.quality() == EvaluationQuality::preview, "exact Preview pause");
  check(DocumentCodec::encode(editor_.session.document()) == authored, "source preserved");
  // Exercise genuine background GPU completion, then the first Interactive
  // scrub to a frame which foreground presentation has never warmed.
  workspace_.animation_mode = true; workspace_.timeline_expanded = true; workspace_.timeline_height = 500;
  apply_layout(); canvas_->fit_canvas();
  cache.clear(session->id); editor_.timeline.set_current_frame(0); canvas_->submit_scene();
  editor_.timeline.cache_playback_range(0, 11);
  const auto idle_ready = [&] {
    auto context = editor_.timeline.playback_context(); context.quality = cache.quality();
    for (int frame = 0; frame <= 11; ++frame)
      if (cache.coverage(context, frame) != PlaybackCoverage::resident) return false;
    return !session->building && !session->rendering;
  };
  QElapsedTimer idle_fill; idle_fill.start();
  while (!idle_ready() && idle_fill.elapsed() < 120000) { QApplication::processEvents(); QThread::msleep(1); }
  const auto idle_gpu_fill_ms = idle_fill.nsecsElapsed() / 1e6;
  check(idle_ready(), "idle GPU range completes before being advertised ready");
  const auto hits_before_scrub = cache.metrics().frame_hits;
  QElapsedTimer first_scrub; first_scrub.start();
  editor_.timeline.set_current_frame(11, true); timeline_->transport()->refresh(); canvas_->submit_scene();
  const auto first_idle_scrub_ms = first_scrub.nsecsElapsed() / 1e6;
  const bool first_idle_scrub_hit = cache.metrics().frame_hits > hits_before_scrub;
  check(first_idle_scrub_hit, "first scrub reuses background-completed GPU frame");
  editor_.timeline.finish_frame_scrub(); canvas_->submit_scene();
  check(editor_.frame.quality() == EvaluationQuality::preview && DocumentCodec::encode(editor_.session.document()) == authored,
      "idle caching and scrub release preserve exact Preview and authored state");
  const auto before_collapse = editor_.timeline.playback_context();
  workspace_.timeline_expanded = false; apply_layout(); canvas_->submit_scene(); timeline_->transport()->refresh();
  const auto after_collapse = editor_.timeline.playback_context();
  check(before_collapse.view_scale != after_collapse.view_scale && before_collapse.source == after_collapse.source,
      "desktop collapse refits the canvas without invalidating source data");
  auto* ruler = dynamic_cast<TimelineOverview*>(timeline_->transport()->findChild<QWidget*>("timelineOverview"));
  int collapsed_orange_pixels{};
  if (ruler && ruler->isVisible()) {
    const auto image = timeline_->grab().toImage(); const auto dpr = image.devicePixelRatio();
    const auto strip = ruler->mapTo(timeline_, QPoint(int(ruler->frameX(5)), ruler->height() - 3));
    for (int y = int(std::ceil(strip.y() * dpr)); y < int(std::floor((strip.y() + 3) * dpr)); ++y)
      for (int x = int(std::ceil(strip.x() * dpr)); x < int(std::floor((strip.x() + 4) * dpr)); ++x)
        if (image.rect().contains(x, y) && image.pixelColor(x, y) == QColor("#f59a45")) ++collapsed_orange_pixels;
  }
  check(collapsed_orange_pixels > 0, "actual collapsed desktop retains orange coverage after fitted-canvas resize");
  const auto metrics = cache.metrics();
  QJsonObject report{{"passed", passed}, {"performance_accepted", false}, {"full_normative_trace", !quick},
      {"platform", motion_path_platform_metadata(*this)}, {"phases", phases},
      {"ram_budget_bytes", double(metrics.ram_limit)}, {"gpu_budget_estimated_bytes", double(metrics.gpu_limit)},
      {"detected_gpu_driver_budget_bytes", double(automatic_budgets.gpu_memory_budget)},
      {"initial_auto_ram_budget_bytes", double(automatic_budgets.ram_limit)}, {"initial_auto_gpu_budget_bytes", double(automatic_budgets.gpu_limit)},
      {"peak_ram_bytes", double(metrics.peak_ram)}, {"peak_gpu_estimated_bytes", double(metrics.peak_gpu)},
      {"peak_scratch_reserved_bytes", double(metrics.peak_scratch)}, {"peak_workers", int(metrics.peak_workers)},
      {"worker_limit", int(metrics.worker_limit)}, {"fill_ms", fill_ms}, {"filled_frames", double(filled_frames)},
      {"scene_item_count", int(editor_.frame.scene().items.size())}, {"draw_item_bytes", int(sizeof(DrawItem))},
      {"requested_frames", double(requested_frames)}, {"budget_limited", fill_budget_limited},
      {"disk_bytes", double(metrics.disk_bytes)}, {"disk_writes", double(metrics.disk_writes)},
      {"readbacks", double(metrics.readbacks)}, {"readback_bytes", double(metrics.readback_bytes)},
      {"ten_warm_traces_private_growth_bytes", memory_after - memory_before},
      {"ten_warm_traces_ledger_growth_bytes", double(cache_after.ram) - double(cache_before.ram)},
      {"timed_presented_frames", double(presented)}, {"timed_clock_ms", clock_ms},
      {"timed_presentations_per_second", presented * 1000.0 / clock_ms}, {"exact_pause_ms", pause_ms},
      {"idle_gpu_fill_ms", idle_gpu_fill_ms}, {"first_idle_cached_scrub_ms", first_idle_scrub_ms},
      {"first_idle_cached_scrub_hit", first_idle_scrub_hit},
      {"collapsed_timeline_orange_pixels", collapsed_orange_pixels},
      {"measurement", "Native production presentation. Controlled replay reports command-to-present, not physical input latency. Disk is session-local. The 600-frame set may exceed the declared budget; only resident hits skip both evaluation and drawing."},
      {"unmeasured", "Physical input-to-present; GPU execution time; exact allocator/scratch attribution; Windows device-budget qualification."}};
  configure(previous);
  QFile result(output + "/report.json");
  check(result.open(QIODevice::WriteOnly) && result.write(QJsonDocument(report).toJson()) > 0, "report output");
  QApplication::exit(passed ? 0 : 1);
}

}  // namespace vecto_desktop
