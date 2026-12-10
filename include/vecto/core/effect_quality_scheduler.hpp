#pragma once
#include "vecto/core/geometry_evaluation_context.hpp"

#include <chrono>
#include <cstdint>
#include <optional>

namespace vecto::core {

struct QualityRequest final {
  std::uint64_t document_generation{};
  EvaluationQuality quality{EvaluationQuality::preview};
  friend bool operator==(const QualityRequest&, const QualityRequest&) = default;
};
// Generation-checked, toolkit-independent convergence policy. Release requests
// Preview immediately; a quiet 500 ms requests Final. Publication never moves
// backward in generation or quality.
class EffectQualityScheduler final {
 public:
  void begin_interaction(std::uint64_t generation,
                         std::chrono::steady_clock::time_point now) noexcept;
  [[nodiscard]] QualityRequest release(
      std::uint64_t generation,
      std::chrono::steady_clock::time_point now) noexcept;
  [[nodiscard]] std::optional<QualityRequest> poll(
      std::chrono::steady_clock::time_point now) noexcept;
  [[nodiscard]] bool accept(QualityRequest publication) noexcept;
  [[nodiscard]] std::uint64_t generation() const noexcept;
  [[nodiscard]] EvaluationQuality presented_quality() const noexcept;

 private:
  std::uint64_t generation_{};
  EvaluationQuality presented_{EvaluationQuality::interactive};
  std::chrono::steady_clock::time_point last_input_{};
  bool final_requested_{};
};

}  // namespace vecto::core
