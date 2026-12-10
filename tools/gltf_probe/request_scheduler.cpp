#include "request_scheduler.hpp"
#include "ring_platform.hpp"
#include "fixture_scene.hpp"
#include "probe_budget.hpp"
#ifdef VECTO_GLTF_GENERAL_SCENE
#include "renderer/gltf/reference_scene.hpp"
#endif
#include <cstdlib>
#include <map>
#include <filament/Engine.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <filament/Camera.h>
#include <filament/SwapChain.h>
#include <utils/EntityManager.h>
#include <algorithm>
#include <condition_variable>
#include <optional>
#include <thread>
#include <cstdio>
namespace vecto::gltf_probe {
struct RequestScheduler::State {
    struct Request { uint64_t sequence; double seconds; Epochs epochs; std::chrono::steady_clock::time_point issued; };
    RingPlatform& platform; // Owner outlives this scheduler and its joined worker.
    const unsigned width, height;
    ProbeBudget* budget;
    const uint64_t extent_epoch;
    std::mutex mutex;
    std::condition_variable changed;
    Epochs epochs;
    std::optional<Request> pending;
    uint64_t sequence{};
    std::atomic<uint64_t> submitted{}, coalesced{};
    std::atomic<bool> stopping{}, stopped{}, initialized{}, notification{};
    std::vector<double> delay_ms;
    std::map<uint32_t,double> gpu_ms;
    uint32_t gpu_through{};
    std::size_t reported_samples{},reported_gpu{};
    std::thread worker;
    State(RingPlatform& p,unsigned w,unsigned h,Epochs e,ProbeBudget* b):platform(p),width(w),height(h),budget(b),extent_epoch(e.extent),epochs(e) {
        delay_ms.reserve(8192);
        platform.set_ready_callback([this] { notification.store(true); changed.notify_one(); });
        worker=std::thread([this] { run(); });
    }
    ~State() {
        // Shutdown is intentionally explicit: joining without UI consumption can deadlock
        // imported binary semaphores. The UI must pump until stopped before destruction.
        require(stopped.load(),"Scheduler destroyed before asynchronous stop completed");
        worker.join(); platform.set_ready_callback({});
    }
    void report_block() {
        std::vector<double> gpu;
        for (const auto& [id,value]:gpu_ms) {gpu_through=std::max(gpu_through,id);gpu.push_back(value);}
        require(reported_gpu+gpu.size()>0,"No GPU frame duration samples available");
        if (!gpu.empty()) {
            std::sort(gpu.begin(),gpu.end());
            std::printf("Scheduler GPU-frame: samples=%zu p50_ms=%.3f p95_ms=%.3f max_ms=%.3f (bounded block, Filament GPU timestamps; excludes Skia/native presentation)\n",
                gpu.size(),gpu[gpu.size()/2],gpu[(gpu.size()*95-1)/100],gpu.back());
            reported_gpu+=gpu.size();gpu_ms.clear();
        }
        require(reported_samples+delay_ms.size()>0,"No scheduler samples");
        if (!delay_ms.empty()) {
            std::sort(delay_ms.begin(),delay_ms.end());
            std::printf("Scheduler request-to-submit: samples=%zu coalesced=%llu p50_ms=%.3f p95_ms=%.3f max_ms=%.3f (bounded block, includes seek; not present or input-to-photon)\n",
                delay_ms.size(),static_cast<unsigned long long>(coalesced.load()),delay_ms[delay_ms.size()/2],delay_ms[(delay_ms.size()*95-1)/100],delay_ms.back());
            reported_samples+=delay_ms.size();delay_ms.clear();
        }
    }
    void run() {
        auto* engine=filament::Engine::Builder().backend(filament::Engine::Backend::VULKAN).platform(&platform).build();
        require(engine,"Worker Filament engine unavailable");
        auto* renderer=engine->createRenderer(); auto* scene=engine->createScene(); auto* view=engine->createView();
        const auto camera_entity=utils::EntityManager::get().create();
        auto* camera=engine->createCamera(camera_entity); camera->setExposure(16,1.f/125,100);
        view->setScene(scene); view->setCamera(camera); view->setViewport({0,0,width,height});
        view->setPostProcessingEnabled(false); view->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
        view->setAntiAliasing(filament::AntiAliasing::NONE); view->setDithering(filament::Dithering::NONE);
        filament::Renderer::ClearOptions clear; clear.clear=true; clear.discard=true; clear.clearColor={0,0,0,0};
        renderer->setClearOptions(clear);
        std::unique_ptr<FixtureScene> fixture;
#ifdef VECTO_GLTF_GENERAL_SCENE
        std::unique_ptr<renderer::gltf::ReferenceScene> reference;
        std::shared_ptr<void> asset_retirement;
        if (const char* path=std::getenv("VECTO_GLTF_PROBE_SOURCE")) {
            require(budget,"General source proof requires shared resource budget");
            auto source=core::load_gltf_source(path,budget->ledger());
            reference=std::make_unique<renderer::gltf::ReferenceScene>(*engine,*scene,std::move(source),
                budget->ledger(),VECTO_GLTF_MATERIAL_DIRECTORY,
                std::getenv("VECTO_GLTF_PROBE_THREE_LIGHTS")?3U:1U);
            asset_retirement=reference->retirement_hold();
        } else
#endif
        fixture=std::make_unique<FixtureScene>(*engine,*scene);
        RingPlatform::Request target{{width,height}};
        auto* swapchain=engine->createSwapChain(&target,filament::SwapChain::CONFIG_TRANSPARENT);
        engine->flushAndWait(); // Worker initialization only; never UI/interacting frame.
        initialized.store(true);
        const auto collect_gpu=[&] {
            for (const auto& frame:renderer->getFrameInfoHistory(renderer->getMaxFrameHistorySize()))
                if (frame.gpuFrameDuration>=0 && frame.frameId>gpu_through) {
                    if (gpu_ms.contains(frame.frameId)) continue;
                    if (gpu_ms.size()==8192) report_block();
                    require(gpu_ms.size()<8192,"GPU timing storage bound exceeded");
                    gpu_ms[frame.frameId]=double(frame.gpuFrameDuration)/1000000.;
                }
        };
        bool in_flight=false; uint64_t produced_at=0;
        for (;;) {
            if (in_flight && platform.produced.load()!=produced_at) in_flight=false;
            std::optional<Request> request;
            {
                std::unique_lock lock(mutex);
                if (stopping && !in_flight && !platform.external_pending()) break;
                if (!stopping && pending && !in_flight && platform.can_render()) {
                    request=std::move(pending); pending.reset();
                }
                if (!request) { changed.wait_for(lock,std::chrono::milliseconds(1)); continue; }
            }
#ifdef VECTO_GLTF_GENERAL_SCENE
            if (reference) reference->seek(request->seconds,*camera,double(width)/height);
            else
#endif
            {
                fixture->seek(request->seconds);
                fixture->seek_camera(request->seconds,*camera,double(width)/height);
            }
            platform.prepare_frame(request->sequence);
            if (renderer->beginFrame(swapchain)) {
                produced_at=platform.produced.load(); in_flight=true;
                renderer->render(view); renderer->endFrame(); ++submitted;
                const auto delay=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-request->issued).count();
                if (delay_ms.size()==8192) report_block();
                require(delay_ms.size()<8192,"Scheduler timing storage bound exceeded"); delay_ms.push_back(delay);
            }
            engine->flush(); collect_gpu();
        }
        engine->flushAndWait(); collect_gpu(); platform.drain(); // Worker-only offline retirement boundary.
#ifdef VECTO_GLTF_GENERAL_SCENE
        reference.reset();
#endif
        fixture.reset(); engine->destroy(swapchain); engine->destroy(view); engine->destroy(scene);
        engine->destroyCameraComponent(camera_entity); utils::EntityManager::get().destroy(camera_entity);
        engine->destroy(renderer); filament::Engine::destroy(&engine);
#ifdef VECTO_GLTF_GENERAL_SCENE
        asset_retirement.reset();
#endif
        stopped.store(true);
    }
};
RequestScheduler::RequestScheduler(RingPlatform& p,unsigned w,unsigned h,Epochs e,ProbeBudget* b):state_(std::make_unique<State>(p,w,h,e,b)) {}
RequestScheduler::~RequestScheduler()=default;
uint64_t RequestScheduler::request(double seconds,Epochs epochs) {
    auto& s=*state_; const std::lock_guard lock(s.mutex);
    if (s.stopping || epochs.extent!=s.extent_epoch || epochs.document!=s.epochs.document || epochs.source!=s.epochs.source || epochs.extent!=s.epochs.extent) return 0;
    if (s.pending) ++s.coalesced;
    const auto sequence=++s.sequence;
    s.platform.set_request_epoch(sequence);
    s.pending=State::Request{sequence,seconds,epochs,std::chrono::steady_clock::now()};
    s.changed.notify_one(); return sequence;
}
void RequestScheduler::cancel(Epochs epochs) {
    auto& s=*state_; const std::lock_guard lock(s.mutex);
    s.epochs=epochs; s.pending.reset(); s.platform.set_request_epoch(++s.sequence); s.changed.notify_one();
}
void RequestScheduler::stop() {
    auto& s=*state_; const std::lock_guard lock(s.mutex);
    s.stopping=true; s.pending.reset(); s.platform.set_request_epoch(++s.sequence); s.changed.notify_one();
}
bool RequestScheduler::stopped() const { return state_->stopped.load(); }
bool RequestScheduler::ready() const { return state_->initialized.load(); }
bool RequestScheduler::take_ready() { return state_->notification.exchange(false); }
uint64_t RequestScheduler::submitted() const { return state_->submitted.load(); }
uint64_t RequestScheduler::coalesced() const { return state_->coalesced.load(); }
void RequestScheduler::report() const {
    require(stopped(),"Report scheduler only after stop");
    state_->report_block();
}
}
