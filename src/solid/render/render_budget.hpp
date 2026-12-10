#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace vecto::solid {
enum class RenderAllocation : unsigned { shared, scenes, films, replay, textures, bodies, staging, count };
inline constexpr std::size_t kDefaultRenderBudget=std::size_t(2)<<30;
class RenderBudgetExceeded final : public std::runtime_error {
 public:
  RenderBudgetExceeded();
  RenderBudgetExceeded(RenderAllocation, std::size_t requested, std::size_t used, std::size_t limit);
};
// One ledger is owned by a rendering service/job. Reservations outlive their
// owner when immutable completions still pin a resource.
class RenderBudget final : public std::enable_shared_from_this<RenderBudget> {
 public:
  static constexpr unsigned classes=unsigned(RenderAllocation::count);
  using Usage=std::array<std::size_t,classes>;
  struct Reservation final {
    std::shared_ptr<RenderBudget> budget;
    RenderAllocation kind;
    std::size_t bytes;
    void resize(std::size_t);
    ~Reservation();
  };
  // Class limits partition the default total (and cap smaller ones). A larger,
  // device-sized total is one pool: every class may use all of it.
  explicit RenderBudget(std::size_t total=kDefaultRenderBudget);
  [[nodiscard]] std::shared_ptr<Reservation> reserve(RenderAllocation,std::size_t);
  [[nodiscard]] Usage usage() const;
  [[nodiscard]] std::size_t bytes() const;
  [[nodiscard]] std::size_t peak_bytes() const;
  [[nodiscard]] std::size_t available(RenderAllocation) const;
  [[nodiscard]] std::size_t limit(RenderAllocation) const;
  // The device total, lowered while GPU memory is under pressure
  // (core::GpuMemoryPressure): growth stops at the cap; nothing already held is released.
  [[nodiscard]] std::size_t total() const;
  // SIZE_MAX removes the cap. A cap below the bytes in use refuses every new reservation.
  void cap_total(std::size_t cap);
 private:
  mutable std::mutex mutex_;
  std::size_t total_,cap_{SIZE_MAX},used_{},peak_{};
  [[nodiscard]] std::size_t free_locked() const noexcept;
  Usage limits_{256ULL<<20,256ULL<<20,768ULL<<20,512ULL<<20,512ULL<<20,512ULL<<20,128ULL<<20};
  Usage usage_{};
  void release(RenderAllocation,std::size_t) noexcept;
  void resize(Reservation&,std::size_t);
};
}
