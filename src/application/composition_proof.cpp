#include "vecto/application/composition_proof.hpp"

namespace vecto::application {
namespace {

constexpr ProofScene kScene{
    .canvas = {21, 25, 31, 255},
    .artboard = {100.0F, 72.0F, 824.0F, 576.0F, 8.0F, {249, 250, 252, 255}},
    .accents = {{{270.0F, 205.0F, 310.0F, 205.0F, 28.0F, {37, 99, 235, 255}},
                 {565.0F, 365.0F, 135.0F, 100.0F, 22.0F, {249, 115, 22, 255}}}},
    .label = "Vecto Windows composition proof",
};

}  // namespace

const ProofScene& immutable_composition_proof_scene() noexcept { return kScene; }

void ProofInputModel::accept(InputEvent event) noexcept {
  ++count_;
  event.sequence = count_;
  last_ = event;
}

std::uint64_t ProofInputModel::event_count() const noexcept { return count_; }

const InputEvent& ProofInputModel::last_event() const noexcept { return last_; }

PresentationAction CompositionResizePolicy::observe(PhysicalSize requested) noexcept {
  pending_ = requested;
  if (requested.empty()) {
    return PresentationAction::suspend_zero_extent;
  }
  if (active_.empty()) {
    return PresentationAction::stage_replacement;
  }
  if (requested == active_) {
    return PresentationAction::no_change;
  }
  return PresentationAction::retain_and_scale;
}

void CompositionResizePolicy::committed(PhysicalSize size) noexcept {
  active_ = size;
  pending_ = size;
}

PhysicalSize CompositionResizePolicy::active_size() const noexcept { return active_; }

PhysicalSize CompositionResizePolicy::pending_size() const noexcept { return pending_; }

bool GenerationBudget::begin_staging() noexcept {
  if (staging_ == max_staging || retiring_ == max_retiring) {
    return false;
  }
  staging_ = 1;
  return true;
}

void GenerationBudget::cancel_staging() noexcept { staging_ = 0; }

bool GenerationBudget::commit_staging() noexcept {
  if (staging_ != 1 || retiring_ == max_retiring) {
    return false;
  }
  staging_ = 0;
  if (active_ == 1) {
    retiring_ = 1;
  }
  active_ = 1;
  return true;
}

void GenerationBudget::retire_completed() noexcept { retiring_ = 0; }

void GenerationBudget::reset() noexcept {
  active_ = 0;
  staging_ = 0;
  retiring_ = 0;
}

std::uint32_t GenerationBudget::active() const noexcept { return active_; }
std::uint32_t GenerationBudget::staging() const noexcept { return staging_; }
std::uint32_t GenerationBudget::retiring() const noexcept { return retiring_; }

}  // namespace vecto::application
