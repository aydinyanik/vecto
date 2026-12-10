#include "probe_budget.hpp"
#include "gpu_resources.hpp"
#include "vecto/core/resource_budget.hpp"
#include <cstdio>
#include <atomic>
namespace vecto::gltf_probe {
struct ProbeBudget::State {
    core::ResourceBudget ledger;
    std::atomic<std::size_t> targets{};
    core::ResourceBudget::Lease estimated;
    explicit State(std::size_t limit) : ledger(limit) {}
};
ProbeBudget::ProbeBudget(std::size_t limit) : state_(std::make_unique<State>(limit)) {
    constexpr std::size_t mib=1024*1024;
    // Measured whole-process usage was ~456 MiB at 2048. Reserve 768 MiB for
    // estimated non-target overhead, plus require 512 MiB target/resize headroom.
    // This admits only our fixed six-joint fixture and bounded <=2048 targets.
    if (limit<1280*mib || limit>2048*mib) throw core::ResourceLimit("bounded glTF fixture admission requires 1280 MiB");
    state_->estimated=state_->ledger.reserve(768*mib,"estimated Filament/Skia/driver overhead");
}
ProbeBudget::~ProbeBudget() = default;
std::shared_ptr<void> ProbeBudget::reserve_target(std::size_t bytes) {
    struct Target final {
        core::ResourceBudget::Lease lease;
        std::atomic<std::size_t>& counter;
        std::size_t bytes;
        Target(core::ResourceBudget::Lease value,std::atomic<std::size_t>& count,std::size_t size)
            :lease(std::move(value)),counter(count),bytes(size) { counter.fetch_add(bytes); }
        ~Target() { counter.fetch_sub(bytes); }
    };
    return std::make_shared<Target>(state_->ledger.reserve(bytes,"exact glTF target memory"),state_->targets,bytes);
}
std::size_t ProbeBudget::target_bytes() const { return state_->targets.load(); }
const core::ResourceBudget& ProbeBudget::ledger() const { return state_->ledger; }
void ProbeBudget::finish() {
    state_->estimated.reset();
    const auto usage=state_->ledger.usage();
    require(usage.used==0,"GPU target budget charges survived engine retirement");
    std::printf("Budget ledger retired: used=%zu peak_charged=%zu limit=%zu (768 MiB estimated overhead, targets exact)\n",
        usage.used,usage.peak,usage.limit);
}
}
