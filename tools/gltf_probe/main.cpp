#include "ring_platform.hpp"
#include "fixture_scene.hpp"
#ifdef VECTO_PROBE_REAL_PAINT
#include "vecto_device.hpp"
#include "probe_budget.hpp"
#include "request_scheduler.hpp"
#include "vecto/core/resource_budget.hpp"
#endif
#include <cstdlib>
#include <cmath>
#include <filament/Engine.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <filament/Camera.h>
#include <filament/SwapChain.h>
#include <utils/EntityManager.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

#ifdef VECTO_PROBE_NATIVE
namespace vecto::gltf_probe { int native_proof(int argc, char** argv); int stress_proof(int argc,char** argv); int production_proof(int argc,char** argv); }
#endif
int main(int argc, char** argv) {
    using namespace vecto::gltf_probe;
#ifdef VECTO_PROBE_NATIVE
    if (argc==2 && !std::strcmp(argv[1],"production")) return production_proof(argc,argv);
    if (argc==2 && !std::strcmp(argv[1],"stress")) return stress_proof(argc,argv);
    if (argc==2 && !std::strcmp(argv[1],"native")) return native_proof(argc,argv);
#endif
#ifdef VECTO_PROBE_REAL_PAINT
    if (argc==2 && !std::strcmp(argv[1],"scheduler")) return scheduler_proof();
#endif
    require(argc == 2 && (!std::strcmp(argv[1], "single") || !std::strcmp(argv[1], "dedicated")),
        "Usage: vecto-gltf-ring single|dedicated");
    const bool single = !std::strcmp(argv[1], "single");
    const bool admission=std::getenv("VECTO_GLTF_PROBE_UNSAFE_ACQUIRE")==nullptr;
    uint64_t admission_deferred=0;
    const bool scene_mode=std::getenv("VECTO_GLTF_PROBE_SCENE") != nullptr;
#ifdef VECTO_PROBE_REAL_PAINT
    std::shared_ptr<ProbeBudget> budget;
    try {
        const auto limit=std::getenv("VECTO_GLTF_PROBE_BUDGET_MIB");
        budget=std::make_shared<ProbeBudget>(size_t(limit ? std::atoi(limit) : 1280)*1024*1024);
    } catch (const vecto::core::ResourceLimit& error) {
        std::fprintf(stderr,"Budget rejected before engine/device creation: %s\n",error.what());
        return 2;
    }
#endif
    RingPlatform platform(single);
#ifdef VECTO_PROBE_REAL_PAINT
    platform.set_target_budget([budget](VkDeviceSize bytes) { return budget->reserve_target(size_t(bytes)); });
#endif
    filament::backend::VulkanPlatform::VulkanSharedContext shared;
    void* shared_pointer=nullptr;
#ifdef VECTO_PROBE_REAL_PAINT
    std::unique_ptr<VectoDevice> device;
    if (std::getenv("VECTO_GLTF_PROBE_VECTO_DEVICE")) {
        require(!single && !std::getenv("VECTO_GLTF_PROBE_EXTERNAL"),"Production lease mode requires dedicated queues and no external mode");
        device=std::make_unique<VectoDevice>(); shared=device->shared(); shared_pointer=&shared;
        platform.set_shared_queues(shared.graphicsQueueIndex,device->consumer_index());
    }
#else
    require(!std::getenv("VECTO_GLTF_PROBE_VECTO_DEVICE"),"Production device mode requires real-paint build");
#endif
    auto* engine = filament::Engine::Builder().backend(filament::Engine::Backend::VULKAN)
        .platform(&platform).sharedContext(shared_pointer).build();
    require(engine != nullptr, "Filament engine unavailable");
    auto* renderer = engine->createRenderer();
    auto* scene = engine->createScene();
    auto* view = engine->createView();
    auto camera_entity = utils::EntityManager::get().create();
    auto* camera = engine->createCamera(camera_entity);
    camera->setProjection(45.0, 1.0, 0.1, 10.0);
    camera->lookAt({0, 0, 2}, {0, 0, 0});
    if (scene_mode) { camera->lookAt({3,2.8,5}, {0,1,0}); camera->setExposure(16, 1.f/125, 100); }
    view->setScene(scene); view->setCamera(camera);
    view->setPostProcessingEnabled(false);
    view->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
    view->setAntiAliasing(filament::View::AntiAliasing::NONE);
    view->setDithering(filament::View::Dithering::NONE);
    if (std::getenv("VECTO_GLTF_PROBE_MSAA")) {
        filament::View::MultiSampleAntiAliasingOptions msaa;
        msaa.enabled=true; msaa.sampleCount=4;
        view->setMultiSampleAntiAliasingOptions(msaa);
    }
    filament::Renderer::ClearOptions clear;
    clear.clearColor = {2.0f, 0.25f, 0.125f, 0.5f}; clear.clear = true; clear.discard = true;
    if (scene_mode) clear.clearColor={0,0,0,0};
    renderer->setClearOptions(clear);
    std::unique_ptr<FixtureScene> fixture;
    if (scene_mode) fixture=std::make_unique<FixtureScene>(*engine,*scene);
    // Fixed probe settings, not document properties or an importer UI.
    const unsigned repetitions=std::getenv("VECTO_GLTF_PROBE_REPETITIONS") ? unsigned(std::atoi(std::getenv("VECTO_GLTF_PROBE_REPETITIONS"))) : 1;
    require(repetitions>=1 && repetitions<=10,"Repetition count outside bounded range");
    const bool large=std::getenv("VECTO_GLTF_PROBE_LARGE") != nullptr;
    for (unsigned repetition=0;repetition<repetitions;++repetition) {
    for (const uint32_t size : large ? std::array<uint32_t,2>{1024,2048} : scene_mode ? std::array<uint32_t,2>{256,384} : std::array<uint32_t,2>{64,96}) {
        RingPlatform::Request request{{size, size}};
        platform.prepare_external(request.extent);
        auto* swapchain = engine->createSwapChain(&request, filament::SwapChain::CONFIG_TRANSPARENT);
        view->setViewport({0, 0, size, size});
        engine->flushAndWait(); // Offline generation setup before nonblocking admission starts.
        bool pending=false;
        uint64_t submitted_at=0;
        const auto target = platform.produced.load() + 120;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (platform.produced.load() < target && std::chrono::steady_clock::now() < deadline) {
            if (pending && platform.produced.load()>submitted_at) pending=false;
            if (admission && (pending || !(platform.consume_external(), platform.can_render()))) {
                ++admission_deferred;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            if (fixture) {
                const double source_seconds=std::fmod(double(platform.produced.load()) / 60., 2.);
                fixture->seek(source_seconds);
                fixture->seek_camera(source_seconds,*camera,1.);
            }
            platform.prepare_frame();
            if (renderer->beginFrame(swapchain)) {
                submitted_at=platform.produced.load(); pending=true;
                renderer->render(view); renderer->endFrame();
            }
            engine->flush();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(platform.produced.load() >= target, "Ring made insufficient progress");
        // Offline test/retirement boundary only. No per-frame synchronous GPU wait.
        engine->flushAndWait();
        platform.consume_external(); platform.drain();
        platform.verify_clear();
        if (fixture) {
            const auto capture_seek=[&]() {
                const auto previous=platform.copied.load();
                for (int retry=0; retry<200 && platform.copied.load()==previous; ++retry) {
                    if (!admission || (platform.consume_external(), platform.can_render())) {
                        platform.prepare_frame();
                        if (renderer->beginFrame(swapchain)) { renderer->render(view); renderer->endFrame(); }
                    }
                    engine->flushAndWait();
                    platform.consume_external(); platform.drain();
                    if (platform.copied.load()==previous) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                require(platform.copied.load()>previous, "Offline seek did not produce an accepted frame");
                return platform.capture();
            };
            std::vector<uint16_t> reference;
            for (const double t:{.37,1.2,.37}) {
                fixture->seek(t); fixture->seek_camera(t,*camera,1.);
                auto pixels=capture_seek();
                if (reference.empty()) reference=std::move(pixels);
                else if (t==.37) require(reference==pixels,"Imported camera+skin random seek changed F16 pixels");
                else require(reference!=pixels,"Imported camera+skin sample had no visible effect");
            }
            std::vector<uint16_t> first_endpoint;
            for (const double endpoint:{0.,2.}) {
                fixture->seek(endpoint); fixture->seek_camera(endpoint,*camera,1.);
                const auto at_endpoint=capture_seek();
                if (endpoint==0) first_endpoint=at_endpoint;
                else require(first_endpoint!=at_endpoint,"Imported camera alone had no visible effect at equal skin poses");
                const double outside=endpoint==0 ? -4. : 8.;
                fixture->seek(outside); fixture->seek_camera(outside,*camera,1.);
                require(at_endpoint==capture_seek(),"Imported camera+skin clamp changed endpoint F16 pixels");
            }
            // Native render-camera overrides remain separate from imported source animation.
            reference.clear();
            for (const double t:{.37,1.2,.37}) {
                fixture->seek(t);
                if (t==1.2) camera->lookAt({-3,3,5},{0,1,0});
                else camera->lookAt({3,2.8,5},{0,1,0});
                auto pixels=capture_seek();
                if (reference.empty()) reference=std::move(pixels);
                else if (t==.37) require(reference==pixels,"Scripted camera restore changed F16 pixels");
                else require(reference!=pixels,"Scripted camera offset had no visible effect");
            }
            // Aspect handling is checked against renderer projection, with source framing preserved.
            fixture->seek_camera(.37,*camera,2.);
            fixture->seek_camera(.37,*camera,.5);
            fixture->seek_camera(.37,*camera,1.);
            std::printf("Exact repeated-seek/camera-restore pixels verified: %ux%u\n",size,size);
            std::printf("Imported camera+skin samples, inclusive clamps and aspect framing verified: %ux%u\n",size,size);
            if (std::getenv("VECTO_GLTF_PROBE_VECTO_PAINT")) platform.verify_cached_paint();
            const auto before_cancel=platform.capture();
            platform.defer_external_retirement(); // Exercise a written-but-never-consumed external slot.
            const auto cancelled_before=platform.cancelled.load();
            for (int retry=0;retry<200 && platform.cancelled.load()==cancelled_before;++retry) {
                if ((platform.consume_external(), platform.can_render())) {
                    platform.prepare_frame();
                    if (renderer->beginFrame(swapchain)) {
                        // Invalidate before render/endFrame can enqueue this result for publication.
                        platform.invalidate_request();
                        renderer->render(view); renderer->endFrame();
                    }
                }
                engine->flushAndWait(); platform.consume_external(); platform.drain();
                if (platform.cancelled.load()==cancelled_before) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            require(platform.cancelled.load()==cancelled_before+1,"Cancelled request did not retire exactly once");
            require(before_cancel==platform.capture(),"Cancelled frame replaced the retained composition");
            std::printf("Cancellation verified: stale epoch retired without replacing retained image\n");
        }
        engine->destroy(swapchain); engine->flushAndWait();
        // Filament may retain the old target until the next frame or engine teardown.
    }
    platform.report_memory(repetition+1);
    platform.report_latency();
    }
    require(platform.slot_mask == 7, "Not every ring slot was exercised");
    fixture.reset();
    engine->destroy(view); engine->destroy(scene); engine->destroy(renderer);
    engine->destroyCameraComponent(camera_entity); utils::EntityManager::get().destroy(camera_entity);
    filament::Engine::destroy(engine);
    require(platform.image_bytes == 0, "Ring target allocations remained after engine teardown");
#ifdef VECTO_PROBE_REAL_PAINT
    device.reset(); // Retire the probe's production-device leases before its estimate.
    platform.retire_external();
    budget->finish();
#endif
    std::printf("Success: mode=%s producer_queue=%u consumer_queue=%u produced=%llu copied=%llu dropped=%llu cancelled=%llu stalls=%llu peak_target_bytes=%llu admission_deferred=%llu\n",
        argv[1], platform.producer_queue.load(), platform.consumer_queue.load(),
        static_cast<unsigned long long>(platform.produced.load()),
        static_cast<unsigned long long>(platform.copied.load()),
        static_cast<unsigned long long>(platform.dropped.load()),
        static_cast<unsigned long long>(platform.cancelled.load()),
        static_cast<unsigned long long>(platform.acquire_stalls.load()),
        static_cast<unsigned long long>(platform.peak_image_bytes.load()),
        static_cast<unsigned long long>(admission_deferred));
}
