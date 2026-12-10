#pragma once
#include <cstddef>
#include <memory>
namespace vecto::core { class ResourceBudget; }
namespace vecto::gltf_probe {
// Fixture-only admission estimate. Does not intercept Filament or driver allocations.
class ProbeBudget final {
public:
    explicit ProbeBudget(std::size_t limit);
    ~ProbeBudget();
    std::shared_ptr<void> reserve_target(std::size_t bytes);
    void finish();
    const core::ResourceBudget& ledger() const;
    std::size_t target_bytes() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
