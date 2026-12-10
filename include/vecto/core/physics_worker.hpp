#pragma once
#include "vecto/core/physics_evaluation.hpp"
#include <optional>

namespace vecto::core {
// Bounded latest-request mailbox. The worker is the sole owner of solver state.
class PhysicsWorker final {
 public:
  PhysicsWorker();
  ~PhysicsWorker();
  PhysicsWorker(const PhysicsWorker&) = delete;
  // Share the evaluator's immutable rest definitions across requests and replay.
  // Completed frames are retained (bounded) and answered without waiting on or
  // interrupting the solver, which keeps simulating toward its latest target.
  // Results are shared immutable publications; callers never copy populations.
  [[nodiscard]] std::shared_ptr<const PhysicsFrame> request(std::shared_ptr<const std::vector<PhysicsDefinition>> worlds,
                                                           double frame, std::string& error);
  [[nodiscard]] bool cached(const std::shared_ptr<const std::vector<PhysicsDefinition>>& worlds, double frame) const;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::core
