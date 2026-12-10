#include "vecto/core/effect_quality_scheduler.hpp"

namespace vecto::core {
namespace {
unsigned rank(EvaluationQuality quality) noexcept {
  return static_cast<unsigned>(quality);
}
}  // namespace

void EffectQualityScheduler::begin_interaction(
    std::uint64_t generation, std::chrono::steady_clock::time_point now) noexcept {
  if (generation < generation_) return;
  generation_ = generation;
  presented_ = EvaluationQuality::interactive;
  last_input_ = now;
  final_requested_ = false;
}

QualityRequest EffectQualityScheduler::release(
    std::uint64_t generation, std::chrono::steady_clock::time_point now) noexcept {
  if (generation >= generation_) {
    generation_ = generation;
    last_input_ = now;
    final_requested_ = false;
  }
  return {generation_, EvaluationQuality::preview};
}

std::optional<QualityRequest> EffectQualityScheduler::poll(
    std::chrono::steady_clock::time_point now) noexcept {
  if (final_requested_ || generation_ == 0 ||
      now - last_input_ < std::chrono::milliseconds(500)) return std::nullopt;
  final_requested_ = true;
  return QualityRequest{generation_, EvaluationQuality::final};
}

bool EffectQualityScheduler::accept(QualityRequest publication) noexcept {
  if (publication.document_generation != generation_ ||
      rank(publication.quality) < rank(presented_)) return false;
  presented_ = publication.quality;
  return true;
}

std::uint64_t EffectQualityScheduler::generation() const noexcept {
  return generation_;
}

EvaluationQuality EffectQualityScheduler::presented_quality() const noexcept {
  return presented_;
}

}  // namespace vecto::core
