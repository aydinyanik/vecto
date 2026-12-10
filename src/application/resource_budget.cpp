#include "vecto/core/resource_budget.hpp"
#include <algorithm>
#include <mutex>
#include <string>
#include <utility>

namespace vecto::core {
ResourceLimit::ResourceLimit(std::string_view stage)
    : std::runtime_error("Output memory budget exceeded: " + std::string(stage)) {}
struct ResourceBudget::State final {
  mutable std::mutex mutex;
  Usage usage;
  explicit State(std::size_t limit) : usage{limit, 0, 0} {}
  void replace(std::size_t old, std::size_t bytes, std::string_view stage) {
    const std::scoped_lock lock(mutex);
    const auto retained = usage.used - old;
    if (bytes > usage.limit - retained) throw ResourceLimit(stage);
    usage.used = retained + bytes;
    usage.peak = std::max(usage.peak, usage.used);
  }
  void release(std::size_t bytes) noexcept {
    const std::scoped_lock lock(mutex);
    usage.used -= bytes;
  }
};
ResourceBudget::ResourceBudget(std::size_t limit) : state_(std::make_shared<State>(limit)) {}
ResourceBudget::Lease::Lease(std::shared_ptr<State> state, std::size_t bytes)
    : state_(std::move(state)), bytes_(bytes) {}
ResourceBudget::Lease::~Lease() { reset(); }
ResourceBudget::Lease::Lease(Lease&& other) noexcept
    : state_(std::move(other.state_)), bytes_(std::exchange(other.bytes_, 0)) {}
ResourceBudget::Lease& ResourceBudget::Lease::operator=(Lease&& other) noexcept {
  if (this != &other) {
    reset(); state_ = std::move(other.state_); bytes_ = std::exchange(other.bytes_, 0);
  }
  return *this;
}
void ResourceBudget::Lease::reset() noexcept {
  if (state_) state_->release(bytes_);
  state_.reset(); bytes_ = 0;
}
void ResourceBudget::Lease::resize(std::size_t bytes, std::string_view stage) {
  if (!state_) throw std::logic_error("Cannot resize an empty resource lease");
  state_->replace(bytes_, bytes, stage); bytes_ = bytes;
}
ResourceBudget::Lease ResourceBudget::reserve(std::size_t bytes, std::string_view stage) const {
  state_->replace(0, bytes, stage);
  return Lease(state_, bytes);
}
ResourceBudget::Usage ResourceBudget::usage() const noexcept {
  const std::scoped_lock lock(state_->mutex);
  return state_->usage;
}
} // namespace vecto::core
