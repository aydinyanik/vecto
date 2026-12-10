#include "gltf_performance_workflow.hpp"
#include "desktop_window.hpp"
#include "renderer/gltf/layer_session.hpp"
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QCoreApplication>
#include <QtCore/QEventLoop>
#include <QtGui/QMouseEvent>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>
namespace vecto_desktop {
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
double p95(std::vector<double> values){require(!values.empty(),"Empty shared-scene timing sample");std::ranges::sort(values);return values[static_cast<std::size_t>(std::ceil(values.size()*.95))-1];}
std::size_t rss(){std::ifstream input("/proc/self/status");std::string line;while(std::getline(input,line))if(line.starts_with("VmRSS:"))return std::stoull(line.substr(6))*1024;return 0;}
}
void qualify_filament_performance(VectoWindow& window,const QDir& output,vecto::core::Uuid owner) {
#ifdef _WIN32
  (void)window;(void)output;(void)owner;throw std::runtime_error("Shared-scene completion timing requires the Linux present-feedback path");
#else
  auto& editor=window.editor();auto& canvas=window.canvas();
  require(qEnvironmentVariableIsSet("VECTO_GLTF_DESKTOP_TIMING"),"Shared-scene timing requires FIFO present feedback");
  require(editor.session.clear_selection().ok,"Clear selection for shared-scene timing");window.sync_panels({});
  std::ofstream rows(output.filePath("shared-scene-timing.tsv").toStdString());
  rows<<"repetition\tsample\tframe\ttotal_ms\tlast_full_evaluation_ms\tseek_cpu_ms\tgpu_completed_ms\tworker_cpu_ms\tready_ms\tcompositor_cpu_ms\tpresent_wait_ms\tstale_submissions\tcached_present_ms\n";
  std::ofstream summaries(output.filePath("shared-scene-repetitions.tsv").toStdString());
  summaries<<"repetition\tsamples\ttotal_p95_ms\tlast_full_evaluation_p95_ms\tseek_cpu_p95_ms\tgpu_completed_p95_ms\tgpu_samples\tworker_cpu_p95_ms\tready_p95_ms\tcompositor_cpu_p95_ms\tpresent_wait_p95_ms\tcached_present_p95_ms\tstale_submissions\trss_bytes\tsk_cache_bytes\tsk_limit_bytes\tapp_texture_bytes\tlocal_video_bytes\tretained_bytes\tengines\tmaterials\trebinds\n";
  const auto wait=[&](auto predicate){QElapsedTimer timer;timer.start();while(!predicate()){require(timer.elapsed()<60000,"Shared-scene presentation deadline");QCoreApplication::processEvents(QEventLoop::AllEvents,1);}};
  const auto complete=[&](std::uint64_t target,QElapsedTimer& deadline){require(target>0,"No actual FIFO presentation submission");wait([&]{require(deadline.elapsed()<60000,"Shared-scene presentation deadline");const auto feedback=canvas.presentation_feedback();require(feedback.result==VK_SUCCESS || feedback.result==VK_NOT_READY || feedback.result==VK_TIMEOUT || feedback.result==VK_SUBOPTIMAL_KHR,"FIFO presentation completion unavailable");return feedback.completed>=target;});};
  const auto submit_complete=[&]{QElapsedTimer deadline;deadline.start();const auto before=canvas.presentation_feedback().submitted;canvas.submit_scene();wait([&]{require(deadline.elapsed()<60000,"Shared-scene presentation deadline");return canvas.presentation_feedback().submitted>before;});complete(before+1,deadline);};
  for(int warm=0;warm<10;++warm){require(editor.timeline.set_current_frame(warm).ok,"Warm shared-scene seek");canvas.submit_scene();wait([&]{return canvas.native_layers_ready();});submit_complete();}
  const auto reset_observer=std::shared_ptr<void>(nullptr,[&](void*){canvas.observe_presentation_submissions({});});
  const bool diagnostic=qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_PERFORMANCE_DIAGNOSTIC");
  const auto trace=[&](const char* stage,unsigned sample){if(qEnvironmentVariableIsSet("VECTO_FILAMENT_LATENCY_TRACE"))std::fprintf(stderr,"Filament input stage=%s sample=%u at_us=%lld\n",stage,sample,static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));};
  const auto initial=vecto::renderer::gltf::layer_lifetime_stats();bool passed=true;std::vector<double> all_total;std::size_t total_stale{};std::uint64_t last_gpu_sample=initial.gpu_samples;
  for(int repetition=0;repetition<(diagnostic?1:10);++repetition){
    QElapsedTimer period;period.start();std::vector<double> total,evaluation,seek_cpu,gpu,worker,ready,compositor,present,cached;std::size_t stale{};unsigned sample{};
    while(diagnostic?sample<120:period.elapsed()<60000){
      const auto frame=static_cast<int>((sample+repetition*17)%60);std::uint64_t first_current{};std::size_t old{};
      canvas.observe_presentation_submissions([&](std::uint64_t id){if(canvas.native_layers_ready()){if(!first_current)first_current=id;}else ++old;});
      const auto previous_evaluation=editor.frame.metrics().updates;QElapsedTimer elapsed;elapsed.start();trace("seek",sample);require(editor.timeline.set_current_frame(frame).ok,"Measured shared-scene seek");
      const double seek_ms=elapsed.nsecsElapsed()/1e6;trace("submit",sample);canvas.submit_scene();trace("submitted",sample);
      wait([&]{return canvas.native_layers_ready();});trace("ready",sample);const double ready_ms=elapsed.nsecsElapsed()/1e6;
      if(!first_current)canvas.submit_scene();const auto render=canvas.metrics();
      if(render.last_render_stages.enabled){const auto& s=render.last_render_stages;std::fprintf(stderr,"Filament presenter sample=%u prepare_ms=%.3f display_ms=%.3f overlay_ms=%.3f flush_ms=%.3f present_ms=%.3f acquire_ms=%.3f fence_ms=%.3f present_cpu_ms=%.3f\n",sample,s.prepare_ms,s.display_ms,render.last_overlay_duration_ms,s.flush_ms,s.present_ms,(s.acquire_image.end_ns-s.acquire_image.begin_ns)/1e6,(s.signal_frame_fence.end_ns-s.signal_frame_fence.begin_ns)/1e6,s.queue_present.thread_cpu_ns/1e6);std::fprintf(stderr,"Filament flush sample=%u flush_ms=%.3f flush_cpu_ms=%.3f submit_ms=%.3f submit_cpu_ms=%.3f\n",sample,(s.flush_commands.end_ns-s.flush_commands.begin_ns)/1e6,s.flush_commands.thread_cpu_ns/1e6,(s.submit_commands.end_ns-s.submit_commands.begin_ns)/1e6,s.submit_commands.thread_cpu_ns/1e6);}
      wait([&]{require(elapsed.elapsed()<60000,"Shared-scene presentation deadline");return first_current!=0;}); // A busy display slot may defer the ready body's actual submission.
      const double submitted_ms=elapsed.nsecsElapsed()/1e6;complete(first_current,elapsed);const double total_ms=elapsed.nsecsElapsed()/1e6;canvas.observe_presentation_submissions({});
      // Serialized requests make superseded-request drops zero by construction; old
      // body submissions while this request is outstanding remain visible separately.
      stale+=old;
      elapsed.restart();submit_complete();const double cached_ms=elapsed.nsecsElapsed()/1e6;
      const auto evaluated=editor.frame.metrics();const double evaluator=evaluated.updates>previous_evaluation?evaluated.last_duration_ms:0.;
      const auto timing=vecto::renderer::gltf::layer_lifetime_stats();double gpu_ms{};
      if(timing.gpu_samples>last_gpu_sample){gpu_ms=timing.gpu_ns/1e6;gpu.push_back(gpu_ms);last_gpu_sample=timing.gpu_samples;}
      seek_cpu.push_back(seek_ms);worker.push_back(timing.worker_ns/1e6);
      total.push_back(total_ms);all_total.push_back(total_ms);evaluation.push_back(evaluator);ready.push_back(ready_ms);compositor.push_back(render.last_renderer_duration_ms);present.push_back(total_ms-submitted_ms);cached.push_back(cached_ms);
      rows<<repetition<<'\t'<<sample++<<'\t'<<frame<<'\t'<<total_ms<<'\t'<<evaluator<<'\t'<<seek_ms<<'\t'<<gpu_ms<<'\t'<<timing.worker_ns/1e6<<'\t'<<ready_ms<<'\t'<<render.last_renderer_duration_ms<<'\t'<<total_ms-submitted_ms<<'\t'<<old<<'\t'<<cached_ms<<'\n';
    }
    const auto resources=canvas.renderer_resources(true);const auto metrics=canvas.metrics();const auto lifetime=vecto::renderer::gltf::layer_lifetime_stats();
    summaries<<repetition<<'\t'<<sample<<'\t'<<p95(total)<<'\t'<<p95(evaluation)<<'\t'<<p95(seek_cpu)<<'\t'<<p95(gpu)<<'\t'<<gpu.size()<<'\t'<<p95(worker)<<'\t'<<p95(ready)<<'\t'<<p95(compositor)<<'\t'<<p95(present)<<'\t'<<p95(cached)<<'\t'<<stale<<'\t'<<rss()<<'\t'<<resources.skia_cache_bytes<<'\t'<<resources.skia_cache_limit<<'\t'<<resources.app_texture_bytes<<'\t'<<resources.local_video_bytes<<'\t'<<metrics.retained_cache_bytes<<'\t'<<lifetime.engines-initial.engines<<'\t'<<lifetime.material_uploads-initial.material_uploads<<'\t'<<lifetime.target_rebinds-initial.target_rebinds<<'\n';summaries.flush();rows.flush();
    std::printf("Shared-scene repetition: %d samples=%u total_p95_ms=%.6f rss_bytes=%zu\n",repetition,sample,p95(total),rss());std::fflush(stdout);
    passed=passed && p95(total)<=16.7 && metrics.interactive_readbacks==0 && lifetime.engines==initial.engines && lifetime.material_uploads==initial.material_uploads;total_stale+=stale;
  }
  const bool paint_trace=qEnvironmentVariableIsSet("VECTO_FILAMENT_PAINT_TRACE");
  if(diagnostic){require(all_total.size()==120,"Incomplete shared-scene diagnostic samples");std::printf("Diagnostic: shared-scene120seek total_p95_ms=%.6f acceptance=not-run\n",p95(all_total));if(!paint_trace)return;}
  std::ofstream paint_rows(output.filePath("shared-scene-paint.tsv").toStdString());paint_rows<<"reference_visible\tsample\tstroke_to_present_ms\tfilament_renders\tmaterial_uploads\ttarget_rebinds\n";
  std::vector<double> paint_visible,paint_hidden;
  const auto pointer=[&](QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons held){QMouseEvent event(type,point,canvas.mapToGlobal(point.toPoint()),button,held,Qt::NoModifier);QCoreApplication::sendEvent(&canvas,&event);QCoreApplication::processEvents(QEventLoop::AllEvents,1);};
  for(int visible=1;visible>=0;--visible){
    if(!visible){require(editor.session.set_selection(owner).ok && editor.properties.set_properties({{"node.enabled",false}}).ok,"Hide cached reference for paint baseline");}
    require(editor.session.clear_selection().ok,"Clear paint benchmark selection");
    canvas.activate_paint_field_tool(true);canvas.setFocus();
    window.sync_panels({});canvas.submit_scene();wait([&]{return canvas.native_layers_ready();});submit_complete();
    for(unsigned sample=0;sample<16;++sample){
      const auto history=editor.session.undo_size();const auto cached_before=vecto::renderer::gltf::layer_lifetime_stats();const QPointF start(canvas.rect().center());QElapsedTimer elapsed;elapsed.start();
      if(paint_trace)std::fprintf(stderr,"Filament measured paint begin visible=%d sample=%u rendered=%llu\n",visible,sample,static_cast<unsigned long long>(cached_before.rendered_frames));
      pointer(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
      for(int step=1;step<=12;++step)pointer(QEvent::MouseMove,start+QPointF(step*5,-step*2),Qt::NoButton,Qt::LeftButton);
      pointer(QEvent::MouseButtonRelease,start+QPointF(60,-24),Qt::LeftButton,Qt::NoButton);
      wait([&]{return !editor.session.transaction_active();});
      require(!editor.session.document().raster.paint_layers().empty() && editor.session.undo_size()==history+1,"Measured real paint stroke did not commit");
      canvas.submit_scene();wait([&]{return canvas.native_layers_ready();});submit_complete();const double ms=elapsed.nsecsElapsed()/1e6;
      const auto cached_after=vecto::renderer::gltf::layer_lifetime_stats();
      (visible?paint_visible:paint_hidden).push_back(ms);paint_rows<<visible<<'\t'<<sample<<'\t'<<ms<<'\t'<<cached_after.rendered_frames-cached_before.rendered_frames<<'\t'<<cached_after.material_uploads-cached_before.material_uploads<<'\t'<<cached_after.target_rebinds-cached_before.target_rebinds<<'\n';
      if(paint_trace)std::fprintf(stderr,"Filament measured paint end visible=%d sample=%u renders=%llu materials=%llu rebinds=%llu\n",visible,sample,
          static_cast<unsigned long long>(cached_after.rendered_frames-cached_before.rendered_frames),
          static_cast<unsigned long long>(cached_after.material_uploads-cached_before.material_uploads),
          static_cast<unsigned long long>(cached_after.target_rebinds-cached_before.target_rebinds));
      require(cached_after.rendered_frames==cached_before.rendered_frames &&
          cached_after.material_uploads==cached_before.material_uploads && cached_after.target_rebinds==cached_before.target_rebinds,
          "Paint-only stroke restarted cached Filament rendering or resources");
      require(editor.session.undo().ok,"Undo measured paint stroke");window.sync_panels({});canvas.submit_scene();wait([&]{return canvas.native_layers_ready();});submit_complete();
    }
    canvas.activate_move_tool(false);
  }
  require(editor.session.undo().ok,"Restore cached reference after paint baseline");
  std::printf("Shared-scene paint: visible_samples=%zu hidden_samples=%zu visible_p95_ms=%.6f hidden_p95_ms=%.6f scope=scripted-12-move-stroke-commit-through-observed-present\n",paint_visible.size(),paint_hidden.size(),p95(paint_visible),p95(paint_hidden));
  std::printf("Desktop latency: scope=shared-scene-FIFO-observed total_p95_ms=%.6f stale_submissions=%zu superseded_requests=0 gpu_scope=latest-completed-unpaired\n",p95(all_total),total_stale);
  if(diagnostic){std::puts("Diagnostic: shared-scene paint traced acceptance=not-run");return;}
  require(passed,"Shared-scene 16.7ms responsiveness/lifecycle gate failed; retained timing evidence");
#endif
}
}
