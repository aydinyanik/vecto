#pragma once
#include <cstdint>
#include <memory>
namespace vecto::gltf_probe {
class RingPlatform;
class ProbeBudget;
// Technical proof adapter: immutable requests, worker-owned Filament frontend/driver.
// The UI owns platform and pumps consume_external until stopped() before destroying it.
class RequestScheduler final {
public:
    struct Epochs { uint64_t document{}, source{}, extent{}; };
    RequestScheduler(RingPlatform&, unsigned width, unsigned height, Epochs, ProbeBudget* budget=nullptr);
    ~RequestScheduler();
    RequestScheduler(const RequestScheduler&)=delete;
    RequestScheduler& operator=(const RequestScheduler&)=delete;
    uint64_t request(double source_seconds, Epochs);
    void cancel(Epochs);
    void stop(); // Nonblocking; UI continues pumping ready notifications until stopped().
    bool stopped() const;
    bool ready() const;
    bool take_ready(); // Coalesced driver notification; UI calls consume_external().
    uint64_t submitted() const;
    uint64_t coalesced() const;
    void report() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
int scheduler_proof();
}
