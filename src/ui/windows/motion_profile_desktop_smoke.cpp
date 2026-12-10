#include "desktop_harness_window.hpp"

namespace vecto_desktop {
  void DesktopHarnessWindow::run_motion_profile_handles_smoke(const QString& output) {
    using namespace vecto::core;
    smoke_ = true;
    const auto finish = [&](bool ok, const char* reason) {
      canvas_->motion_path_present_observer = {};
      QDir().mkpath(output);
      QFile report(output+QStringLiteral("/motion-handles.json"));
      if (report.open(QIODevice::WriteOnly)) report.write(QStringLiteral("{\"passed\":%1,\"reason\":\"%2\"}\n")
          .arg(ok ? QStringLiteral("true") : QStringLiteral("false"),QString::fromLatin1(reason)).toUtf8());
      if (!ok) qWarning("FAIL: %s",reason);
      QApplication::exit(ok ? 0 : 1);
    };
    if (!editor_.session.new_document().ok || !editor_.creation.create_rectangle().ok || !editor_.timeline.set_auto_key(true).ok ||
        !editor_.properties.set_properties({{std::string(kTransformPositionX),300.0}}).ok || !editor_.timeline.set_current_frame(30).ok ||
        !editor_.properties.set_properties({{std::string(kTransformPositionX),650.0}}).ok || !editor_.timeline.set_auto_key(false).ok) {
      finish(false,"motion handle fixture failed"); return;
    }
    const auto owner = *editor_.session.selection().primary;
    const auto* track = editor_.session.document().find_base_animation_track(owner,kTransformPositionX);
    const TrackKeyRef first{track->id,track->keys.front().id}, last{track->id,track->keys.back().id};
    if (!editor_.timeline.select_timeline_key(last).ok ||
        !editor_.motion.set_selected_key_procedure(AnimationProcedure{MotionFamily::elastic,MotionDirection::out},MotionKeySide::incoming).ok ||
        !editor_.timeline.set_preview_range(0,120).ok || !editor_.timeline.set_current_frame(15).ok) {
      finish(false,"motion handle profile setup failed"); return;
    }
    workspace_.animation_mode = true; workspace_.timeline_expanded = false;
    sync_panels(); apply_layout();
    vecto::renderer::CanvasOverlay presented;
    // Counts frames that reached the screen; the Linux presenter defers a submit while
    // its frame slot is busy, and only an undeferred submit reports its overlay here.
    int presents = 0;
    canvas_->motion_path_present_observer = [&](std::uint64_t,const auto& overlay) { presented = overlay; ++presents; };
    const auto settle = [&] {
      QElapsedTimer timer; timer.start();
      const int before = presents;
      do {
        QApplication::processEvents(QEventLoop::AllEvents,10);
        canvas_->submit_scene();
      } while ((canvas_->motion_path_diagnostic_job().busy() || presents == before) && timer.elapsed() < 5000);
    };
    settle();
    auto* overview = dynamic_cast<TimelineOverview*>(timeline_->transport()->findChild<QWidget*>(QStringLiteral("timelineOverview")));
    if (!canvas_->renderer_healthy() ||
        presented.motion_paths.empty() || !overview || overview->height() != 66 || overview->motionControls().empty()) {
      finish(false,"native motion path or mini timeline is missing"); return;
    }
    const auto controls = overview->motionControls();
    const auto tail = std::ranges::find(controls,4,&MotionProfileControl::kind);
    if (tail == controls.end() || tail->frame != 45 ||
        !std::ranges::all_of(controls,[](const auto& h) { return h.point.y() == 40; })) {
      finish(false,"mini handles are not centered or Spring's default tail is not 15 frames"); return;
    }
    const auto send = [&](QEvent::Type type,QPointF p,Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
      QMouseEvent event(type,p,canvas_->mapToGlobal(p),type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,modifiers);
      QApplication::sendEvent(canvas_,&event);
    };
    const auto input = MotionPathCache::input(editor_.session.document(),owner);
    const auto end_point = canvas_->view_point_for_world(*MotionPathCache::pivot(input,30));
    const auto start_point = canvas_->view_point_for_world(*MotionPathCache::pivot(input,0));
    (void)editor_.timeline.select_timeline_keys({}); sync_panels(); settle();
    const auto click_baseline = editor_.session.document(); const auto click_history = editor_.session.undo_size();
    send(QEvent::MouseButtonPress,end_point); send(QEvent::MouseMove,end_point+QPointF(2,1));
    send(QEvent::MouseButtonRelease,end_point+QPointF(2,1)); settle();
    if (editor_.timeline.timeline_selection().keys != std::vector{last} || editor_.session.document() != click_baseline ||
        editor_.session.undo_size() != click_history || editor_.session.transaction_active()) {
      finish(false,"viewport click/jitter must only select a key"); return;
    }
    send(QEvent::MouseButtonPress,start_point,Qt::ShiftModifier); send(QEvent::MouseButtonRelease,start_point,Qt::ShiftModifier);
    if (editor_.timeline.timeline_selection().keys.size() != 2) { finish(false,"viewport Shift-click did not add a key"); return; }
    send(QEvent::MouseButtonPress,start_point,Qt::ControlModifier); send(QEvent::MouseButtonRelease,start_point,Qt::ControlModifier);
    if (editor_.timeline.timeline_selection().keys != std::vector{last}) { finish(false,"viewport Ctrl-click did not toggle a key"); return; }
    settle();
    const auto before = editor_.session.document(); const auto history = editor_.session.undo_size();
    const auto before_path = presented.motion_paths.front();
    const auto point = end_point, delta = QPointF(32,20);
    send(QEvent::MouseButtonPress,point); send(QEvent::MouseMove,point+delta*.75); settle();
    if (!editor_.session.transaction_active() || editor_.session.document() == before || presented.motion_paths.empty() ||
        presented.motion_paths.front() == before_path || presented.motion_paths.front()->range != before_path->range ||
        presented.motion_paths.front()->cadence != before_path->cadence) {
      finish(false,"native position-key drag did not update trajectory with frozen range/cadence"); return;
    }
    send(QEvent::MouseButtonRelease,point+delta); settle();
    track = editor_.session.document().find_base_animation_track(first.track);
    const auto moved = MotionPathCache::pivot(MotionPathCache::input(editor_.session.document(),owner),30);
    const auto moved_start = MotionPathCache::pivot(MotionPathCache::input(editor_.session.document(),owner),0);
    if (editor_.session.transaction_active() || editor_.session.undo_size() != history+1 || track->keys.size() != 2 ||
        track->keys.front().frame != 0 || track->keys.back().frame != 30 || !moved || !moved_start ||
        QLineF(canvas_->view_point_for_world(*moved),point+delta).length() > 1e-6 ||
        QLineF(canvas_->view_point_for_world(*moved_start),start_point).length() > 1e-6 ||
        track->keys.front().procedure != before.find_base_animation_track(first.track)->keys.front().procedure ||
        *editor_.session.document().transform_of(owner) != *before.transform_of(owner)) {
      finish(false,"native key drag changed times/base intent or did not reach the exact release position"); return;
    }
    if (!editor_.session.undo().ok || editor_.session.document() != before || !editor_.session.redo().ok || !editor_.session.undo().ok) {
      finish(false,"native motion undo/redo failed"); return;
    }
    sync_panels(); settle();
    const auto cancel_point = end_point;
    send(QEvent::MouseButtonPress,cancel_point); send(QEvent::MouseMove,cancel_point+QPointF(32,-20)); settle();
    send(QEvent::MouseMove,cancel_point+QPointF(40,-30));
    QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier); QApplication::sendEvent(canvas_,&escape);
    send(QEvent::MouseButtonRelease,cancel_point+QPointF(10,-20)); settle();
    if (editor_.session.transaction_active() || editor_.session.document() != before || editor_.session.undo_size() != history) {
      finish(false,"native Escape did not discard motion samples"); return;
    }
    QDir().mkpath(output);
    (void)timeline_->transport()->grab().save(output+QStringLiteral("/mini-timeline.png"));
    canvas_->enable_diagnostic_capture(true); canvas_->submit_scene();
    const auto frame = canvas_->consume_diagnostic_frame(); canvas_->enable_diagnostic_capture(false);
    if (!frame) { finish(false,"native motion handle capture missing"); return; }
    const QImage image(frame->bgra_pixels.data(),static_cast<int>(frame->width),static_cast<int>(frame->height),
        static_cast<int>(frame->width*4U),QImage::Format_ARGB32_Premultiplied);
    if (!image.save(output+QStringLiteral("/viewport.png"))) { finish(false,"native motion handle capture failed"); return; }
    finish(true,"centered mini handles, short Spring tail, viewport key click/drag, live path updates, undo and cancellation verified");
  }
}
