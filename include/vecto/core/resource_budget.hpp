#pragma once
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace vecto::core {
class ResourceLimit final : public std::runtime_error {
 public:
  explicit ResourceLimit(std::string_view stage);
};

// Shared admission ledger for owned output resources. Reserve before allocating;
// move the lease with its resource and release it only after that resource retires.
// Charges are explicit: this is not a process-wide allocation interceptor.
class ResourceBudget final {
  struct State;
 public:
  struct Usage final { std::size_t limit{}, used{}, peak{}; };
  class Lease final {
   public:
    Lease() = default;
    ~Lease();
    Lease(Lease&&) noexcept;
    Lease& operator=(Lease&&) noexcept;
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    void resize(std::size_t bytes, std::string_view stage);
    void reset() noexcept;
    [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
   private:
    friend class ResourceBudget;
    Lease(std::shared_ptr<State>, std::size_t);
    std::shared_ptr<State> state_;
    std::size_t bytes_{};
  };
  explicit ResourceBudget(std::size_t limit);
  [[nodiscard]] Lease reserve(std::size_t bytes, std::string_view stage) const;
  [[nodiscard]] Usage usage() const noexcept;
 private:
  std::shared_ptr<State> state_;
};
} // namespace vecto::core
