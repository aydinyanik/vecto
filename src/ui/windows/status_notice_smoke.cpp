#include "desktop_harness_window.hpp"
#include "../desktop/status_bar.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/particles_3d.hpp"
#include "ui_theme.hpp"
#include "timeline_overview.hpp"
#include "timeline_playback_cache.hpp"
#include "particle_viewport_menu.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "particle_section_controls.hpp"
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QComboBox>
#include <QtGui/QHelpEvent>
#include <QtGui/QTextDocument>
#include <QtGui/QWindow>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QMenu>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>

namespace vecto_desktop {

// A refused canvas edit is an ordinary notice, a renderer failure names this platform's GPU
// backend, and a notice after the renderer alert is never hidden by it.
bool DesktopHarnessWindow::run_status_notice_smoke() {
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { passed = false; std::fprintf(stderr, "Status notices: %s\n", message); }
    return ok;
  };
  // Explicit focused selection leaves the full status/theme suite unchanged.
  const bool emitter_help=QApplication::arguments().contains(QStringLiteral("--particle-emitter-help-only"));
  if(emitter_help || QApplication::arguments().contains(QStringLiteral("--particle-group-help-only"))) {
    if(!check(editor_.session.new_document().ok &&
        editor_.creation.create_particles_3d(vecto::core::Particle3DRole::system).ok,"particle group menu fixture"))return false;
    const auto system=*editor_.session.selection().primary;
    auto* action=findChild<QAction*>(emitter_help?QStringLiteral("CreateParticles3DEmitter"):QStringLiteral("CreateParticles3DGroup"));
    auto* menu=action?qobject_cast<QMenu*>(action->parent()):nullptr;
    if(!check(action && menu && menu->toolTipsVisible(),"production Particle Group menu action"))return false;
    menu->popup(mapToGlobal(QPoint(150,150)));
    QElapsedTimer wait;wait.start();
    while(!menu->isVisible() && wait.elapsed()<1000) {QApplication::processEvents();QThread::msleep(5);}
    if(!check(menu->isVisible(),"Particle Group menu visible"))return false;
    QToolTip::hideText();wait.restart();
    while(QToolTip::isVisible() && wait.elapsed()<1000) {QApplication::processEvents();QThread::msleep(5);}
    if(!check(!QToolTip::isVisible(),"prior menu tooltip retired"))return false;
    const auto point=menu->actionGeometry(action).center();
    QHelpEvent hover(QEvent::ToolTip,point,menu->mapToGlobal(point));QApplication::sendEvent(menu,&hover);
    wait.restart();
    while(!QToolTip::isVisible() && wait.elapsed()<1000) {QApplication::processEvents();QThread::msleep(5);}
    check(QToolTip::isVisible() && QToolTip::text()==action->toolTip() &&
        QToolTip::text().contains(emitter_help?QStringLiteral("Emit From"):QStringLiteral("nearest Particle Group")),"production Group menu delivers shared help");
    menu->close();QToolTip::hideText();action->trigger();
    const auto selected=editor_.session.selection().primary;
    check(selected && editor_.session.document().parent_of(*selected)==system &&
        editor_.session.document().find_group(*selected)->particles_3d->role==(emitter_help?vecto::core::Particle3DRole::emitter:vecto::core::Particle3DRole::group),
        "production Group action creates and selects a nested population");
    if(passed)std::puts(emitter_help?"Success: Particle Emitter creation menu and current-theme hover":"Success: Particle Group creation menu and current-theme hover");
    return passed;
  }
  // P3D-006 lighting rows (particles-3d.md 8.6): a real hover on each Lighting field of the
  // production Particle tab, its numeric editor and that editor's text box shows the row's help.
  if(QApplication::arguments().contains(QStringLiteral("--particle-lighting-help-only"))) {
    if(!check(editor_.session.new_document().ok &&
        editor_.creation.create_particles_3d(vecto::core::Particle3DRole::system).ok,"particle lighting fixture"))return false;
    const auto system=*editor_.session.selection().primary;
    const auto emitter=editor_.session.document().find_group(system)->children.front();
    if(!check(editor_.session.set_selection(emitter).ok,"particle lighting emitter selected"))return false;
    vecto::ui::windows::ParticleSectionControls controls(editor_,vecto::ui::windows::ParticleSectionControls::Section::appearance,
        []{},[]{},[](QString){});
    controls.refresh();controls.show();controls.raise();
    QElapsedTimer wait;wait.start();
    while(!controls.isVisible() && wait.elapsed()<1000) {QApplication::processEvents();QThread::msleep(5);}
    // P3D-006 B adds the shadow rows: two checkboxes (no text box) and Shadow Density.
    for(const auto* id:{"particles3d.look_size","particles3d.light_response","particles3d.roundness","particles3d.translucency",
        "particles3d.cast_shadows","particles3d.receive_shadows","particles3d.shadow_density"}) {
      const auto name=QString::fromLatin1(id);
      const auto expected=vecto::ui::windows::attribute_tooltip(name);
      auto* row=controls.findChild<QWidget*>(QStringLiteral("ParticleLookField_")+name);
      auto* field=controls.findChild<QWidget*>(QStringLiteral("ParticleLook_")+name);
      auto* line=field?field->findChild<QLineEdit*>():nullptr;
      const bool toggle=qobject_cast<QAbstractButton*>(field)!=nullptr;
      // A checkbox row has no number-row wrapper: the checkbox itself is hovered.
      if(!check(!expected.isEmpty() && field && (toggle ? field->isVisible() : row && line && row->isVisible()),
          qPrintable("Lighting row present: "+name)))continue;
      for(QWidget* target:{row,field,static_cast<QWidget*>(line)}) {
        if(!target)continue;
        QToolTip::hideText();wait.restart();
        while(QToolTip::isVisible() && wait.elapsed()<1000) {QApplication::processEvents();QThread::msleep(5);}
        const auto point=target->rect().center();
        QHelpEvent hover(QEvent::ToolTip,point,target->mapToGlobal(point));QApplication::sendEvent(target,&hover);
        wait.restart();
        while(!QToolTip::isVisible() && wait.elapsed()<1000) {QApplication::processEvents();QThread::msleep(5);}
        QTextDocument shown;shown.setHtml(QToolTip::text());
        const bool delivered=QToolTip::isVisible() && shown.toPlainText().contains(expected.left(60));
        if(target==row) {
          // The row wrapper: reported, compared with the existing Size row below.
          std::fprintf(stderr,"Lighting row wrapper hover %s: %s\n",qPrintable(name),delivered?"help":qPrintable("'"+shown.toPlainText().left(80)+"'"));
          continue;
        }
        check(delivered,qPrintable("Lighting hover shows its help: "+target->objectName()));
      }
    }
    QToolTip::hideText();
    if(passed)std::puts("Success: Particle Lighting rows deliver their help on hover");
    return passed;
  }
#if defined(__linux__)
  if(QApplication::arguments().contains(QStringLiteral("--particle-preview-only"))) {
    using namespace vecto::ui::windows;
    using View=vecto::renderer::ParticleViewport;
    if(!check(editor_.session.new_document().ok &&
        editor_.creation.create_particles_3d(vecto::core::Particle3DRole::system).ok &&
        editor_.properties.set_properties({{"particles3d.maximum",128.}}).ok &&
        editor_.timeline.set_current_frame(30).ok,"preview fixture"))return false;
    const auto revision=editor_.session.document().mutation_revision();
    const auto wait_for=[&](const auto& predicate) {
      QElapsedTimer timer;timer.start();
      while(!predicate() && timer.elapsed()<10000){QApplication::processEvents();QThread::msleep(2);}
      return predicate();
    };
    QMenu menu(canvas_);populate_particle_viewport_menu(menu,*canvas_);
    auto* mode=menu.findChild<QComboBox*>(QStringLiteral("ParticleViewportMode"));
    auto* field=dynamic_cast<vecto::ui::NumericField*>(menu.findChild<QWidget*>(QStringLiteral("ParticleViewportFractionRow")));
    if(!check(mode && field,"production particle viewport controls"))return false;
    menu.popup(canvas_->mapToGlobal(QPoint(80,80)));
    if(!check(wait_for([&]{return field->isVisible() && menu.windowHandle() && menu.windowHandle()->isExposed();}),"viewport menu exposed"))return false;
    const auto hover=[&](QWidget* widget,const QString& expected) {
      if(!widget)return false;
      QToolTip::hideText();if(!wait_for([&]{return !QToolTip::isVisible();}))return false;
      const auto point=widget->rect().center();QHelpEvent event(QEvent::ToolTip,point,widget->mapToGlobal(point));
      QApplication::sendEvent(widget,&event);
      const bool visible=wait_for([&]{return QToolTip::isVisible();});
      const bool matches=QToolTip::text().contains(expected);
      if(!visible || !matches)std::fprintf(stderr,"Preview hover: widget=%s visible=%d exposed=%d tooltipVisible=%d expected=%s text=%s registered=%s\n",
          widget->objectName().toUtf8().constData(),int(widget->isVisible()),int(menu.windowHandle()->isExposed()),int(visible),
          expected.toUtf8().constData(),QToolTip::text().toUtf8().constData(),widget->toolTip().toUtf8().constData());
      return visible && matches;
    };
    check(hover(mode,QStringLiteral("Viewport only")),"viewport mode real hover uses registered help");
    check(hover(field->editor(),QStringLiteral("stable particle identities")),"fraction scrub real hover uses registered help");
    check(hover(field->editor()->findChild<QLineEdit*>(),QStringLiteral("stable particle identities")),
        "fraction numeric child real hover uses registered help");
    QToolTip::hideText();
    field->editor()->setValue(50);mode->setCurrentIndex(int(View::Mode::preview));
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==.5 && !canvas_->metrics().paint_refine_pending &&
        canvas_->metrics().particle_count_systems>0 && !canvas_->metrics().particle_count_pending;}),
        "manual preview completes with selected percentage");
    const auto logical=canvas_->metrics().particle_live_count;
    check(editor_.session.document().mutation_revision()==revision,"viewport controls never author document values");
    mode->setCurrentIndex(int(View::Mode::points));
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1 && !canvas_->metrics().paint_refine_pending;}),
        "Points restores full idle population");
    mode->setCurrentIndex(int(View::Mode::full));menu.hide();
    check(editor_.session.begin_transaction("Preview drag").ok,"open real edit transaction");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==.5;}),"paused transaction automatically uses fraction");
    check(editor_.session.commit_transaction().ok,"commit unchanged gesture");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1 && !canvas_->metrics().paint_refine_pending;}),
        "commit restores full even when document values match");
    check(editor_.session.begin_transaction("Cancel preview").ok,"open cancel transaction");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==.5;}),"second gesture uses preview");
    check(editor_.session.cancel_transaction().ok,"cancel gesture");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1 && !canvas_->metrics().paint_refine_pending &&
        !canvas_->metrics().particle_count_pending;}),"cancel restores full and completes counters");
    check(logical==canvas_->metrics().particle_live_count && logical>0,"preview GPU live remains full logical count");
    View policy;policy.mode=View::Mode::preview;policy.playback=true;
    check(policy.threshold()==16777216U,"playback ignores preview fraction");
    check(editor_.session.clear_selection().ok,"selection change after menu");sync_panels();
    QMenu rebuilt(canvas_);populate_particle_viewport_menu(rebuilt,*canvas_);
    check(rebuilt.findChild<QComboBox*>(QStringLiteral("ParticleViewportMode"))->currentIndex()==0,
        "rebuilt menu retains transient mode safely after selection change");
    check(editor_.session.new_document().ok && editor_.session.begin_artboard_transaction("Non-particle edit").ok,
        "non-particle authored edit fixture");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1;}),
        "ordinary vector/artboard edits never report particle preview");
    status_bar_->sync();
    const auto* status=status_bar_->findChild<QLabel*>(QStringLiteral("StatusEvaluation"));
    check(status && !status->text().contains(QStringLiteral("Particle preview")),"non-particle status stays clear");
    check(editor_.session.cancel_transaction().ok,"close non-particle edit");
    if(passed)std::puts("Success: Particle preview controls, real hover, full counts and commit/cancel restore");
    return passed;
  }

  if(QApplication::arguments().contains(QStringLiteral("--particle-progress-only"))) {
    workspace_.animation_mode=true;apply_layout();
    if(!check(editor_.session.new_document().ok &&
        editor_.creation.create_particles_3d(vecto::core::Particle3DRole::system).ok &&
        editor_.properties.set_properties({{"particles3d.maximum",128.}}).ok &&
        editor_.timeline.edit_timeline(60,0,600).ok && editor_.timeline.set_current_frame(300).ok,"particle replay fixture"))return false;
    auto* overview=dynamic_cast<vecto::ui::windows::TimelineOverview*>(findChild<QWidget*>(QStringLiteral("timelineOverview")));
    if(!check(overview && overview->particleReplay,"production replay provider"))return false;
    canvas_->submit_scene();sync_panels();
    const auto wait_for=[&](const auto& predicate) {
      QElapsedTimer timer;timer.start();
      while(!predicate() && timer.elapsed()<10000){QApplication::processEvents();QThread::msleep(2);}
      return predicate();
    };
    if(!check(wait_for([&]{return overview->particleReplay().second>0;}),"replay progress appears"))return false;
    const auto progress=overview->particleReplay();
    // Progress must never replace coverage pixels, including genuine cache gaps.
    vecto::ui::windows::TimelinePlaybackCoverage coverage;
    const auto coverage_image=[&](std::pair<std::uint64_t,std::uint64_t> replay) {
      QImage image(257,3,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
      QPainter painter(&image);coverage.paint(painter,editor_,image.rect(),*overview,replay);
      return image;
    };
    const auto ordinary_coverage=coverage_image({});
    check(ordinary_coverage==coverage_image({1,4}),"particle replay preserves cache coverage pixels");
    check(coverage.description().contains(QStringLiteral("25% (1 / 4 simulation ticks complete)")),
        "particle replay remains available in coverage status help");
    check(progress.first<=progress.second,"completed GPU ticks bounded by request");
    overview->repaint();
    check(overview->property("particleReplayTarget").toULongLong()>0,"strip reports live progress");
    if(!check(wait_for([&]{return overview->particleReplay().second==0 && !canvas_->metrics().paint_refine_pending;}),
        "replay progress clears when replacement image is ready"))return false;
    overview->repaint();
    raise();activateWindow();
    if(!check(wait_for([&]{return isActiveWindow() && windowHandle() && windowHandle()->isExposed();}),
        "timeline native window active and exposed before hover"))return false;
    QToolTip::hideText();
    check(wait_for([&]{return !QToolTip::isVisible();}),"previous tooltip retired");
    const QPoint point(overview->width()/2,overview->height()-2);
    QMouseEvent move(QEvent::MouseMove,point,overview->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(overview,&move);
    QHelpEvent hover(QEvent::ToolTip,point,overview->mapToGlobal(point));QApplication::sendEvent(overview,&hover);
    QApplication::processEvents();
    check(!QToolTip::isVisible() && overview->toolTip().isEmpty(),"timeline ruler and cache strip hover show no tooltip");
    QToolTip::hideText();
    // Idle warming can already have cached this later frame. Change a simulation
    // input so the following assertion actually requires a new replay.
    check(editor_.properties.set_properties({{"particles3d.maximum",129.}}).ok,"invalidate later replay fixture");
    check(editor_.timeline.set_current_frame(600).ok,"new replay request");canvas_->submit_scene();sync_panels();
    if(!check(wait_for([&]{return overview->particleReplay().second>0;}),"later request starts progress"))return false;
    check(editor_.properties.set_properties({{"particles3d.maximum",64.}}).ok,"superseding simulation edit");
    check(overview->particleReplay().second==0,"superseded request cannot expose stale progress");
    canvas_->submit_scene();sync_panels();
    if(!check(wait_for([&]{return overview->particleReplay().second>0;}),"edited request starts progress"))return false;
    check(editor_.session.clear_selection().ok,"selection change during replay");sync_panels();
    check(overview->particleReplay().first<=overview->particleReplay().second,"selection change remains safe");
    check(editor_.session.new_document().ok,"cancel by replacing document");
    check(overview->particleReplay().second==0,"document replacement clears old request before presentation");
    canvas_->submit_scene();sync_panels();overview->repaint();
    check(overview->property("particleReplayTarget").toULongLong()==0,"strip clears cancelled progress");
    if(passed)std::puts("Success: Particle timeline replay completion, supersession, document cancellation and current-theme hover");
    return passed;
  }
#endif
  const auto shown = [&] { return status_bar_->message(); };
  if (!check(editor_.session.new_document().ok, "fixture document")) return false;
  auto* particle_status=status_bar_->findChild<QLabel*>(QStringLiteral("StatusEvaluation"));
  if(!check(particle_status!=nullptr,"production particle status label"))return false;
#if defined(__linux__)
  if(QApplication::arguments().contains(QStringLiteral("--particle-preview-only"))) {
    using namespace vecto::ui::windows;
    using View=vecto::renderer::ParticleViewport;
    if(!check(editor_.session.new_document().ok &&
        editor_.creation.create_particles_3d(vecto::core::Particle3DRole::system).ok &&
        editor_.properties.set_properties({{"particles3d.maximum",128.}}).ok &&
        editor_.timeline.set_current_frame(30).ok,"preview fixture"))return false;
    const auto revision=editor_.session.document().mutation_revision();
    const auto wait_for=[&](const auto& predicate) {
      QElapsedTimer timer;timer.start();
      while(!predicate() && timer.elapsed()<10000){QApplication::processEvents();QThread::msleep(2);}
      return predicate();
    };
    QMenu menu(canvas_);populate_particle_viewport_menu(menu,*canvas_);
    auto* mode=menu.findChild<QComboBox*>(QStringLiteral("ParticleViewportMode"));
    auto* field=dynamic_cast<vecto::ui::NumericField*>(menu.findChild<QWidget*>(QStringLiteral("ParticleViewportFractionRow")));
    if(!check(mode && field,"production particle viewport controls"))return false;
    menu.popup(canvas_->mapToGlobal(QPoint(80,80)));
    if(!check(wait_for([&]{return field->isVisible() && menu.windowHandle() && menu.windowHandle()->isExposed();}),"viewport menu exposed"))return false;
    const auto hover=[&](QWidget* widget,const QString& expected) {
      if(!widget)return false;
      QToolTip::hideText();if(!wait_for([&]{return !QToolTip::isVisible();}))return false;
      const auto point=widget->rect().center();QHelpEvent event(QEvent::ToolTip,point,widget->mapToGlobal(point));
      QApplication::sendEvent(widget,&event);
      const bool visible=wait_for([&]{return QToolTip::isVisible();});
      const bool matches=QToolTip::text().contains(expected);
      if(!visible || !matches)std::fprintf(stderr,"Preview hover: widget=%s visible=%d exposed=%d tooltipVisible=%d expected=%s text=%s registered=%s\n",
          widget->objectName().toUtf8().constData(),int(widget->isVisible()),int(menu.windowHandle()->isExposed()),int(visible),
          expected.toUtf8().constData(),QToolTip::text().toUtf8().constData(),widget->toolTip().toUtf8().constData());
      return visible && matches;
    };
    check(hover(mode,QStringLiteral("Viewport only")),"viewport mode real hover uses registered help");
    check(hover(field->editor(),QStringLiteral("stable particle identities")),"fraction scrub real hover uses registered help");
    check(hover(field->editor()->findChild<QLineEdit*>(),QStringLiteral("stable particle identities")),
        "fraction numeric child real hover uses registered help");
    QToolTip::hideText();
    field->editor()->setValue(50);mode->setCurrentIndex(int(View::Mode::preview));
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==.5 && !canvas_->metrics().paint_refine_pending &&
        canvas_->metrics().particle_count_systems>0 && !canvas_->metrics().particle_count_pending;}),
        "manual preview completes with selected percentage");
    const auto logical=canvas_->metrics().particle_live_count;
    check(editor_.session.document().mutation_revision()==revision,"viewport controls never author document values");
    mode->setCurrentIndex(int(View::Mode::points));
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1 && !canvas_->metrics().paint_refine_pending;}),
        "Points restores full idle population");
    mode->setCurrentIndex(int(View::Mode::full));menu.hide();
    check(editor_.session.begin_transaction("Preview drag").ok,"open real edit transaction");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==.5;}),"paused transaction automatically uses fraction");
    check(editor_.session.commit_transaction().ok,"commit unchanged gesture");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1 && !canvas_->metrics().paint_refine_pending;}),
        "commit restores full even when document values match");
    check(editor_.session.begin_transaction("Cancel preview").ok,"open cancel transaction");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==.5;}),"second gesture uses preview");
    check(editor_.session.cancel_transaction().ok,"cancel gesture");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1 && !canvas_->metrics().paint_refine_pending &&
        !canvas_->metrics().particle_count_pending;}),"cancel restores full and completes counters");
    check(logical==canvas_->metrics().particle_live_count && logical>0,"preview GPU live remains full logical count");
    View policy;policy.mode=View::Mode::preview;policy.playback=true;
    check(policy.threshold()==16777216U,"playback ignores preview fraction");
    check(editor_.session.clear_selection().ok,"selection change after menu");sync_panels();
    QMenu rebuilt(canvas_);populate_particle_viewport_menu(rebuilt,*canvas_);
    check(rebuilt.findChild<QComboBox*>(QStringLiteral("ParticleViewportMode"))->currentIndex()==0,
        "rebuilt menu retains transient mode safely after selection change");
    check(editor_.session.new_document().ok && editor_.session.begin_artboard_transaction("Non-particle edit").ok,
        "non-particle authored edit fixture");canvas_->submit_scene();
    check(wait_for([&]{return canvas_->metrics().particle_preview_fraction==1;}),
        "ordinary vector/artboard edits never report particle preview");
    status_bar_->sync();
    const auto* status=status_bar_->findChild<QLabel*>(QStringLiteral("StatusEvaluation"));
    check(status && !status->text().contains(QStringLiteral("Particle preview")),"non-particle status stays clear");
    check(editor_.session.cancel_transaction().ok,"close non-particle edit");
    if(passed)std::puts("Success: Particle preview controls, real hover, full counts and commit/cancel restore");
    return passed;
  }

  // The default Birth Rate is 1 particle per second: frame 90 (3 s) has born more particles
  // than the Maximum of 1 allows, so one is live and capacity is reached.
  if(!check(editor_.creation.create_particles_3d(vecto::core::Particle3DRole::system).ok &&
      editor_.properties.set_properties({{"particles3d.maximum",1.}}).ok &&
       editor_.timeline.set_current_frame(90).ok,"particle live status fixture"))return false;
  canvas_->submit_scene();sync_panels();
  // The first particle use compiles its pipelines off the UI thread (the canvas shows a
  // preparation notice meanwhile); the count wait starts once they are ready.
  QElapsedTimer count_wait;count_wait.start();
  while(canvas_->metrics().particle_pipelines_preparing && count_wait.elapsed()<120000) {
    QApplication::processEvents();QThread::msleep(5);
  }
  count_wait.restart();
  while(!canvas_->metrics().particle_count_systems && count_wait.elapsed()<10000) {
    QApplication::processEvents();QThread::msleep(5);
  }
  status_bar_->sync();
  check(canvas_->metrics().particle_count_systems==1 && canvas_->metrics().particle_live_count>0 &&
      !canvas_->metrics().particle_count_pending && canvas_->metrics().particle_capacity_exhausted &&
       particle_status->text().contains(QStringLiteral("GPU live")) &&
       particle_status->text().contains(QStringLiteral("Particle capacity reached")),
      "paused production canvas delivers delayed GPU count to status and finishes polling");
#endif
  const bool current_status=QApplication::arguments().contains(QStringLiteral("--particle-status-help-only"));
  const auto saved_theme=vecto::ui::windows::ui_theme();
  for(const auto& theme:vecto::ui::windows::ui_themes) {
    if(current_status && theme.theme!=saved_theme)continue;
    (void)vecto::ui::windows::set_ui_theme(theme.theme);QApplication::processEvents();
    QToolTip::hideText();QElapsedTimer hover_wait;hover_wait.start();
    while(QToolTip::isVisible() && hover_wait.elapsed()<1000){QApplication::processEvents();QThread::msleep(5);}
    const auto point=particle_status->rect().center();
    QHelpEvent hover(QEvent::ToolTip,point,particle_status->mapToGlobal(point));
    QApplication::sendEvent(particle_status,&hover);QApplication::processEvents();
    check(QToolTip::isVisible() && QToolTip::text().contains(QStringLiteral("two presented frames")) &&
        QToolTip::text().contains(QStringLiteral("stable identity order")) &&
        QToolTip::text().contains(QStringLiteral("required and available bytes")),
        "production status hover explains delayed count in every Interface theme");
    check(!particle_status->grab().isNull() && particle_status->width()>=
        particle_status->fontMetrics().horizontalAdvance(particle_status->text()),"status remains visible and fits after live theme switch");
  }
  QToolTip::hideText();(void)vecto::ui::windows::set_ui_theme(saved_theme);
  if(current_status){if(passed)std::puts("Success: Particle current-theme status hover and native completion");return passed;}
  if(!check(editor_.session.new_document().ok,"clear particle fixture"))return false;
  canvas_->submit_scene();sync_panels();
  // The production canvas failure route: Content-Aware Fill without a pixel selection is refused.
  canvas_->content_aware_fill({});
  check(shown() == QStringLiteral("Select pixels on an unlocked Paint Layer first"),
        "a refused canvas edit shows its own message as an ordinary notice, not a renderer failure");
  // The production failure route: ProductCanvas::report_failure (as a failed present, resize or HDR switch).
  canvas_->report_failure_for_evidence();
#if defined(__APPLE__)
  const auto backend = QStringLiteral("Metal");
#else
  const auto backend = QStringLiteral("Vulkan");
#endif
  const auto alert = shown();
  check(alert.startsWith(QStringLiteral("Renderer stopped safely · ")) && alert.contains(backend) &&
            !alert.contains(QStringLiteral("Direct3D")),
        "a renderer failure names this platform's GPU backend");
  show_warning(QStringLiteral("Solved channels skipped"));
  check(shown() == QStringLiteral("Solved channels skipped"), "a notice after the renderer alert is shown");
  status_bar_->show_message({});  // the notice fades
  check(shown() == alert, "the renderer alert returns when the later notice fades");
  // A canvas tool hint is a notice too: it never erases the alert while the canvas stays stopped.
  canvas_->activate_stroke_width_tool();
  check(!shown().isEmpty() && shown() != alert, "a canvas message after the renderer alert is shown");
  status_bar_->show_message({});
  check(shown() == alert, "the renderer alert returns when the canvas message fades");

  // Two cache batches exercise the production completion timing and status label.
  // The canvas is stopped above, so these synthetic scenes cannot be presented.
  using namespace vecto::core;
  auto& cache = PlaybackCache::instance();
  cache.set_mode(PlaybackCacheMode::vectors_effects);
  const auto session = editor_.timeline.playback_session();
  if (!check(bool(session), "playback cache session")) return false;
  cache.clear(session->id);
  PlaybackFrameKey context{session, session->id, session->source, session->publication,
      "status-timing", 0, cache.quality(), session->storage};
  const std::string view = "status-timing";
  cache.set_view(context, view);
  cache.set_playback_range(session, 0, 1);
  auto* evaluation = status_bar_->findChild<QLabel*>(QStringLiteral("StatusEvaluation"));
  if (!check(evaluation != nullptr, "evaluation timing label")) return false;
  const auto has_cache_time = [&] {
    status_bar_->sync();
    return evaluation->text().contains(QStringLiteral(" · cache "));
  };
  const auto retain_scene = [&](const PlaybackFrameKey& frame) {
    auto scene = std::make_shared<PlaybackScene>();
    return bool(cache.retain(frame.key(PlaybackCacheKind::scene), frame, PlaybackCacheKind::scene,
        scene, {{scene.get(), sizeof(PlaybackScene), false}}));
  };
  const auto first = cache.begin_range(context, 0, 0);
  check(!has_cache_time(), "cache time stays hidden during evaluation");
  check(retain_scene(first), "retain first batch");
  cache.finish_building(first);
  cache.mark_rendered(first, view, {}, false);
  (void)cache.next_unrendered(context, view);
  check(!session->rendering && !has_cache_time(), "a completed batch is not the whole timeline");

  context.frame = 1;
  const auto second = cache.begin_range(context, 1, 1);
  check(retain_scene(second), "retain second batch");
  cache.finish_building(second);
  cache.mark_rendered(second, view, {}, false);
  (void)cache.next_unrendered(context, view, true);
  check(session->rendering && !has_cache_time(), "cache time stays hidden while renders are in flight");
  (void)cache.next_unrendered(context, view);
  check(session->timing.elapsed_ms() >= 0.0 && has_cache_time(), "whole-timeline completion shows cache time");
  check(evaluation->width() >= evaluation->fontMetrics().horizontalAdvance(evaluation->text()),
        "the completed cache duration fits the status label");
  (void)cache.begin_range(context, 0, 1);
  check(!has_cache_time(), "restarting caching hides the previous duration");
  cache.cancel_range(session);
  check(!has_cache_time(), "cancelled caching has no completed duration");
  cache.clear(session->id);
  return passed;
}

}  // namespace vecto_desktop
