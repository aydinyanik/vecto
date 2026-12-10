#include "request_scheduler.hpp"
#include "ring_platform.hpp"
#include "probe_budget.hpp"
#include "renderer/linux/linux_composition_presenter.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include "renderer/linux/vulkan_transfer_reuse.hpp"
#include <QGuiApplication>
#include <QImage>
#include <QWindow>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <thread>
#include <vector>
namespace vecto::gltf_probe {
namespace {
using Clock=std::chrono::steady_clock;
double ms(Clock::duration value) { return std::chrono::duration<double,std::milli>(value).count(); }
void summary(const char* label,unsigned extent,std::vector<double> samples) {
    require(!samples.empty(),"Native measurement has no samples");
    std::sort(samples.begin(),samples.end());
    std::printf("Native %s: extent=%u samples=%zu p50_ms=%.3f p95_ms=%.3f max_ms=%.3f\n",label,extent,
        samples.size(),samples[samples.size()/2],samples[(samples.size()*95-1)/100],samples.back());
}
}
int native_proof(int argc,char** argv) {
    std::setvbuf(stdout,nullptr,_IOLBF,0);
    require(std::getenv("VECTO_GLTF_PROBE_EXTERNAL") && std::getenv("VECTO_GLTF_PROBE_SCENE"),
        "Native proof requires external production canvas and animated fixture");
    // Qt owns the native window and dispatch. All pixels go through the production
    // Ganesh/Vulkan LinuxCompositionPresenter; there is no Qt painter or backing store.
    QGuiApplication app(argc,argv);
    require(QGuiApplication::platformName()=="xcb","Native proof currently qualifies X11/XWayland only");
    QWindow window; window.setTitle("Vecto — native animated glTF technical gate");
    window.resize(1024,1024); window.show();
    std::printf("Native window: logical=%dx%d dpr=%.3f\n",window.width(),window.height(),window.devicePixelRatio());
    std::string error;
    auto context=renderer::linux_platform::shared_canvas_context(error);
    require(bool(context),error.c_str());
    auto budget=std::make_shared<ProbeBudget>(2048ULL*1024*1024);
    renderer::linux_platform::LinuxCompositionPresenter presenter;
    require(context->present_wait,"Native presentation feedback unsupported on this GPU");
    presenter.enable_presentation_feedback();
    const auto ui=[&] { app.processEvents(); context->context->checkAsyncWorkCompletion(); };
    const auto until=[&](auto condition,auto pump) {
        const auto deadline=Clock::now()+std::chrono::seconds(40);
        while (!condition() && Clock::now()<deadline) { ui(); pump(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
        require(condition(),"Native proof deadline expired");
    };
    until([&] { return window.isExposed(); },[] {});
    require(presenter.initialize({.x11_window=window.winId()},{1024,1024},1),presenter.last_error().c_str());
    for (unsigned generation=1;generation<=2;++generation) {
        const unsigned extent=generation==1 ? 1024 : 2048;
        RingPlatform platform(true);
        platform.set_target_budget([budget](VkDeviceSize bytes) { return budget->reserve_target(size_t(bytes)); });
        platform.prepare_external({extent,extent});
        auto bridge=platform.external_bridge();
        RequestScheduler::Epochs epochs{1,1,generation};
        RequestScheduler scheduler(platform,extent,extent,epochs,budget.get());
        const auto consume=[&] { (void)scheduler.take_ready(); platform.consume_external(); };
        until([&] { return scheduler.ready(); },consume);
        std::array<Clock::time_point,4096> issued{};
        std::vector<double> request_present,paint_present,frame_cpu,interval;
        std::vector<double> request_complete,paint_complete,poll_cpu,poll_interval;
        struct Observation { uint64_t id; Clock::time_point request,paint; };
        std::deque<Observation> observations;
        Clock::time_point last_poll{};
        uint64_t pending_sequence=0,seen_sequence=0,presented=presenter.metrics().frames_presented;
        Clock::time_point pending_paint{},last_present{};
        const auto observe=[&] {
            const auto poll_begin=Clock::now();
            const auto feedback=presenter.poll_presentation_feedback();
            const auto now=Clock::now(); poll_cpu.push_back(ms(now-poll_begin));
            if (last_poll!=Clock::time_point{}) poll_interval.push_back(ms(now-last_poll));
            last_poll=now;
            require(feedback.result==VK_SUCCESS || feedback.result==VK_TIMEOUT || feedback.result==VK_NOT_READY,
                "Native presentation completion failed");
            while (!observations.empty() && observations.front().id<=feedback.completed) {
                const auto item=observations.front(); observations.pop_front();
                if (item.request!=Clock::time_point{}) request_complete.push_back(ms(now-item.request));
                if (item.paint!=Clock::time_point{}) paint_complete.push_back(ms(now-item.paint));
            }
            const auto count=presenter.metrics().frames_presented;
            if (count==presented) return;
            presented=count;
            Observation observation{feedback.submitted,{},pending_paint};
            if (last_present!=Clock::time_point{}) interval.push_back(ms(now-last_present));
            last_present=now;
            if (pending_sequence && pending_sequence!=seen_sequence) {
                require(pending_sequence<issued.size() && issued[pending_sequence]!=Clock::time_point{},"Untracked native request");
                request_present.push_back(ms(now-issued[pending_sequence])); observation.request=issued[pending_sequence]; seen_sequence=pending_sequence;
            }
            if (pending_paint!=Clock::time_point{}) { paint_present.push_back(ms(now-pending_paint)); pending_paint={}; }
            observations.push_back(observation);
        };
        const auto pump=[&] {
            consume();
            if (presenter.presentation_pending()) require(presenter.retry_pending_presentation(),presenter.last_error().c_str());
            observe();
        };
        const auto request=[&](double seconds) {
            const auto now=Clock::now(); const auto id=scheduler.request(seconds,epochs);
            require(id && id<issued.size(),"Native request admission/storage bound"); issued[id]=now; return id;
        };
        request(0.);
        until([&] { return bridge->accepted_request()!=0; },pump);
        const auto start=Clock::now(); auto next_frame=start,next_request=start;
        unsigned frames=0,edits=0;
        // Synthetic time/camera seeks and real paint tile changes. These are command
        // latencies to queue submission and observed FIFO presentation completion.
        // Vulkan does not guarantee precise scanout timing; timeout-zero polls never wait.
        while (Clock::now()-start<std::chrono::seconds(4)) {
            ui(); pump(); const auto now=Clock::now();
            if (now>=next_request) {
                for (unsigned burst=0;burst<8;++burst) request(std::fmod(ms(now-start)/1000.+double(burst)/60.,2.));
                next_request=now+std::chrono::milliseconds(24);
            }
            if (now>=next_frame) {
                const auto begin=Clock::now(); const bool edit=(frames%12)==0;
                auto image=bridge->composed_image(edit);
                if (image) {
                    pending_sequence=bridge->accepted_request();
                    if (edit) { pending_paint=begin; ++edits; }
                    require(presenter.submit_composed_image(std::move(image)),presenter.last_error().c_str()); observe();
                }
                frame_cpu.push_back(ms(Clock::now()-begin)); ++frames;
                next_frame=now+std::chrono::milliseconds(16);
                if (frames==90) {
                    const auto stale=epochs; ++epochs.document; ++epochs.source; scheduler.cancel(epochs);
                    require(!scheduler.request(1.,stale),"Stale document/source request admitted");
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        // Settle an exact seek, then paint and redraw the cached glTF without any new request.
        uint64_t final_id=0;
        for (unsigned attempt=0;attempt<6;++attempt) {
            final_id=request(1.25);
            until([&] { return bridge->consumed_request()>=final_id && !platform.external_pending(); },pump);
            if (bridge->accepted_request()==final_id) break;
            // RingPlatform deliberately drops every fifth produced frame. Reissue
            // the settled source time only after that injected drop has completed.
        }
        require(bridge->accepted_request()==final_id,"Final seek never survived bounded injected drops");
        const auto cached=scheduler.submitted();
        for (unsigned n=0;n<120;++n) {
            ui(); pump(); pending_sequence=bridge->accepted_request();
            require(presenter.submit_composed_image(bridge->composed_image(n==0)),presenter.last_error().c_str());
            observe(); std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        require(cached==scheduler.submitted(),"Cached native painting submitted glTF work");
        bridge->verify_paint_cache();
        until([&] { return observations.empty() && !presenter.presentation_pending(); },pump);
        // One explicit offline readback of the actual swapchain presentation image.
        presenter.enable_diagnostic_capture(true);
        require(presenter.submit_composed_image(bridge->composed_image()),presenter.last_error().c_str());
        auto captured=presenter.consume_diagnostic_frame(); require(bool(captured),"Native diagnostic capture unavailable");
        const auto pixel=captured->bgra_pixels.begin();
        bool varied=false;
        for (size_t p=4;p+3<captured->bgra_pixels.size();p+=4)
            if (!std::equal(pixel,pixel+4,pixel+std::ptrdiff_t(p))) { varied=true; break; }
        require(varied,"Native diagnostic capture is uniform; composition is hidden");
        QImage screenshot(captured->bgra_pixels.data(),int(captured->width),int(captured->height),QImage::Format_ARGB32);
        const auto filename=QString(std::getenv("VECTO_GLTF_PROBE_SOURCE")?"out/gltf-probe/general-native-%1.png":"out/gltf-probe/native-%1.png").arg(extent);
        require(screenshot.save(filename),"Native PNG capture failed"); presenter.enable_diagnostic_capture(false);
        summary("request-to-queue-present",extent,request_present);
        summary("paint-command-to-queue-present",extent,paint_present);
        summary("composition-submit-cpu",extent,frame_cpu);
        summary("queue-present-interval",extent,interval);
        summary("request-to-present-completion-observed",extent,request_complete);
        summary("paint-to-present-completion-observed",extent,paint_complete);
        summary("present-completion-poll-cpu",extent,poll_cpu);
        summary("present-completion-poll-interval",extent,poll_interval);
        const auto resources=presenter.resources();
        std::printf("Native generation: extent=%u frames=%u paint_edits=%u cached_redraws=120 coalesced=%llu dropped=%llu cancelled=%llu exact_targets=%zu device_usage=%llu skia_cache=%zu capture=%s presentation_feedback=fifo_present_wait\n",
            extent,frames,edits,static_cast<unsigned long long>(scheduler.coalesced()),static_cast<unsigned long long>(platform.dropped.load()),
            static_cast<unsigned long long>(platform.cancelled.load()),budget->target_bytes(),static_cast<unsigned long long>(resources.local_video_bytes),
            resources.skia_cache_bytes,filename.toUtf8().constData());
        if (generation==1) {
            request(1.5); // Resize/cancel while the worker has a fresh request.
            window.resize(2048,2048); ui();
            require(presenter.preview_resize({2048,2048}),presenter.last_error().c_str());
            const auto resize_start=Clock::now();
            require(presenter.commit_resize({2048,2048},true),presenter.last_error().c_str());
            std::printf("Native resize commit: extent=2048 cpu_ms=%.3f worker_active=1 (existing capacity growth drains swapchain)\n",ms(Clock::now()-resize_start));
        }
        auto resized=epochs; ++resized.extent; scheduler.cancel(resized);
        require(!scheduler.request(0.,resized),"Changed extent accepted on old allocation");
        const auto stop=Clock::now(); scheduler.stop();
        std::printf("Native stop dispatch: extent=%u cpu_ms=%.3f\n",extent,ms(Clock::now()-stop));
        until([&] { return scheduler.stopped(); },pump); scheduler.report();
        const auto retire=Clock::now(); platform.retire_external(false); bridge.reset();
        std::printf("Native exporter retirement dispatch: extent=%u cpu_ms=%.3f\n",extent,ms(Clock::now()-retire));
        until([&] { return budget->target_bytes()==0; },[] {});
        require(!platform.image_bytes.load(),"Native producer allocation survived shutdown");
    }
    budget->finish();
    const auto final=presenter.shutdown();
    require(final.interactive_readbacks==0,"Interactive native presentation performed readbacks");
    // Offline capture uses the shared transfer pool. Retire its cached blocks while
    // Vulkan/validation are still alive, rather than in process static teardown.
    context.reset();
    auto& transfers=renderer::linux_platform::TransferMemoryPool::shared();
    transfers.release_kept();
    require(!transfers.usage().used && !transfers.usage().kept,"Native diagnostic transfer buffers survived teardown");
    std::printf("Success: native_queue_present=%llu gltf_generations=2 peak_live_gltf_generations=1 real_paint_cached=240 interactive_readbacks=0 offline_captures=2 presentation_feedback=fifo_present_wait pointer_workflow=not_tested\n",
        static_cast<unsigned long long>(final.frames_presented));
    return 0;
}
}
