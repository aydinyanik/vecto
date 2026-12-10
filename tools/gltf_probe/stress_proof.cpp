#include "request_scheduler.hpp"
#include "ring_platform.hpp"
#include "probe_budget.hpp"
#include "renderer/linux/linux_composition_presenter.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include <QGuiApplication>
#include <QWindow>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
namespace vecto::gltf_probe {
int stress_proof(int argc,char** argv) {
    using Clock=std::chrono::steady_clock;
    std::setvbuf(stdout,nullptr,_IOLBF,0);
    require(std::getenv("VECTO_GLTF_PROBE_SOURCE"),"Stress proof requires imported source");
    QGuiApplication app(argc,argv);
    require(QGuiApplication::platformName()=="xcb","Stress proof requires X11/XWayland");
    QWindow window; window.setTitle("Vecto — glTF repeated workload qualification");
    window.resize(1920,1080); window.show();
    std::string error;
    auto context=renderer::linux_platform::shared_canvas_context(error); require(bool(context),error.c_str());
    auto budget=std::make_shared<ProbeBudget>(2048ULL*1024*1024);
    renderer::linux_platform::LinuxCompositionPresenter presenter;
    const auto ui=[&] { app.processEvents(); context->context->checkAsyncWorkCompletion(); };
    const auto until=[&](auto condition,auto pump) {
        const auto deadline=Clock::now()+std::chrono::seconds(40);
        while (!condition() && Clock::now()<deadline) {ui();pump();std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        require(condition(),"Stress workload deadline expired");
    };
    until([&] {return window.isExposed();},[] {});
    require(presenter.initialize({.x11_window=window.winId()},{1920,1080},1),presenter.last_error().c_str());
    RingPlatform platform(true);
    platform.set_target_budget([budget](VkDeviceSize bytes) {return budget->reserve_target(size_t(bytes));});
    platform.prepare_external({1920,1080}); auto bridge=platform.external_bridge();
    RequestScheduler::Epochs epochs{1,1,1};
    RequestScheduler scheduler(platform,1920,1080,epochs,budget.get());
    const auto pump=[&] {
        (void)scheduler.take_ready();platform.consume_external();
        if (presenter.presentation_pending()) require(presenter.retry_pending_presentation(),presenter.last_error().c_str());
    };
    until([&] {return scheduler.ready();},pump);
    require(scheduler.request(0,epochs)!=0,"Initial stress request rejected");
    until([&] {return bridge->accepted_request()!=0;},pump);
    for (unsigned repeat=0;repeat<10;++repeat) {
        std::vector<double> cpu;cpu.reserve(4096);
        const auto start=Clock::now();auto next=start;unsigned frames=0;
        while (Clock::now()-start<std::chrono::seconds(60)) {
            ui();pump();const auto now=Clock::now();
            if(now>=next) {
                const auto begin=Clock::now();
                const double elapsed=std::chrono::duration<double>(now-start).count();
                // Playback, reverse scrubs, and discrete far seeks repeat identically.
                const double source=std::fmod(elapsed<20?elapsed:elapsed<40?60-elapsed:double((frames*37)%600)/60.,10.);
                require(scheduler.request(source,epochs)!=0,"Stress seek rejected");
                auto image=bridge->composed_image((frames%12)==0);
                if(image) require(presenter.submit_composed_image(std::move(image)),presenter.last_error().c_str());
                cpu.push_back(std::chrono::duration<double,std::milli>(Clock::now()-begin).count());
                ++frames;next=now+std::chrono::milliseconds(16);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::sort(cpu.begin(),cpu.end());const auto resources=presenter.resources();
        std::printf("Stress repetition: run=%u size=1920x1080 lights=%u frames=%u cpu_p95_ms=%.3f cpu_max_ms=%.3f device_bytes=%llu skia_bytes=%zu targets=%zu dropped=%llu\n",
            repeat+1,std::getenv("VECTO_GLTF_PROBE_THREE_LIGHTS")?3U:1U,frames,cpu[(cpu.size()*95-1)/100],cpu.back(),
            static_cast<unsigned long long>(resources.local_video_bytes),resources.skia_cache_bytes,budget->target_bytes(),
            static_cast<unsigned long long>(platform.dropped.load()));
    }
    scheduler.stop();until([&] {return scheduler.stopped();},pump);scheduler.report();
    platform.retire_external(false);bridge.reset();until([&] {return budget->target_bytes()==0;},[] {});
    budget->finish();const auto metrics=presenter.shutdown();
    require(metrics.interactive_readbacks==0,"Stress path performed pixel readbacks");
    std::printf("Success: imported stress repetitions=10 seconds_each=60 size=1920x1080 readbacks=0; light editing and multiple references still require production workflow qualification\n");
    return 0;
}
}
