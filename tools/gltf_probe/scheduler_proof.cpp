#include "request_scheduler.hpp"
#include "ring_platform.hpp"
#include "probe_budget.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
namespace vecto::gltf_probe {
int scheduler_proof() {
    require(std::getenv("VECTO_GLTF_PROBE_EXTERNAL") && std::getenv("VECTO_GLTF_PROBE_SCENE"),
        "Scheduler proof requires external production canvas and animated fixture");
    auto budget=std::make_shared<ProbeBudget>(1280ULL*1024*1024);
    uint64_t total_submitted=0,total_coalesced=0;
    for (unsigned generation=1;generation<=2;++generation) {
        // Resize is an explicit offline generation boundary in this bounded proof.
        // Native desktop adapter must pump old-generation retirement asynchronously.
        RingPlatform platform(true);
        platform.set_target_budget([budget](VkDeviceSize bytes) { return budget->reserve_target(size_t(bytes)); });
        const unsigned extent=generation==1 ? 256 : 384;
        platform.prepare_external({extent,extent}); // Actual shared canvas Ganesh, UI owner.
        RequestScheduler::Epochs epochs{1,1,generation};
        RequestScheduler scheduler(platform,extent,extent,epochs);
        const auto pump=[&] {
            // try-lock consumption also runs after a coalesced notification: a driver
            // may publish between notification exchange and the attempted snapshot.
            (void)scheduler.take_ready(); platform.consume_external();
        };
        const auto wait_until=[&](auto condition) {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
            while (!condition() && std::chrono::steady_clock::now()<deadline) {
                pump(); std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            require(condition(),"Scheduler proof deadline expired");
        };
        wait_until([&] { return scheduler.ready(); });
        for (unsigned n=0;n<180;++n) {
            for (unsigned burst=0;burst<8;++burst)
                require(scheduler.request(double((n*8+burst)%120)/60.,epochs)!=0,"Current request rejected");
            if (n==90) {
                const auto old=epochs; ++epochs.document; ++epochs.source; scheduler.cancel(epochs);
                require(scheduler.request(1.,old)==0,"Stale source/document request admitted");
            }
            pump(); std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        const auto before=scheduler.submitted();
        require(scheduler.request(1.25,epochs)!=0,"Final seek rejected");
        wait_until([&] { return scheduler.submitted()>before && platform.produced.load()==scheduler.submitted(); });
        pump();
        wait_until([&] { return !platform.external_pending(); });
        require(scheduler.coalesced()>0 && scheduler.submitted()>0,"Scheduler did not coalesce real frames");
        const auto cached=scheduler.submitted();
        platform.verify_cached_paint(); // Offline pixels, real paint edit; zero Filament requests.
        require(cached==scheduler.submitted(),"Cached paint submitted glTF work");
        auto resized=epochs; ++resized.extent; scheduler.cancel(resized);
        require(scheduler.request(0.,resized)==0,"New extent admitted on old allocation");
        scheduler.stop();
        wait_until([&] { return scheduler.stopped(); });
        scheduler.report(); total_submitted+=scheduler.submitted(); total_coalesced+=scheduler.coalesced();
        require(platform.acquire_stalls.load()==0,"Worker admission reached unsupported acquire failure");
        platform.retire_external(); // UI-only offline retirement after importer destruction.
        require(platform.image_bytes.load()==0,"Scheduler leaked producer target allocation");
    }
    budget->finish();
    std::printf("Success: mode=scheduler generations=2 submitted=%llu coalesced=%llu production_canvas_owner=main filament_frontend=worker admission_max=1 readbacks=offline_only native_present=not_tested\n",
        static_cast<unsigned long long>(total_submitted),static_cast<unsigned long long>(total_coalesced));
    return 0;
}
}
