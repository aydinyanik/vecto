#include "render_budget.hpp"
#include <algorithm>

namespace vecto::solid {
RenderBudgetExceeded::RenderBudgetExceeded() : std::runtime_error("3D rendering suspended: shared memory budget exhausted") {}
RenderBudgetExceeded::RenderBudgetExceeded(RenderAllocation kind,std::size_t requested,std::size_t used,std::size_t limit)
    : std::runtime_error("3D memory budget exhausted: "+std::string(std::array{
        "shared","scenes","films","replay","textures","bodies","staging","total"}.at(unsigned(kind)))+
        " requested "+std::to_string(requested)+" bytes, used "+std::to_string(used)+" / "+std::to_string(limit)) {}
RenderBudget::RenderBudget(std::size_t total) : total_(total) {
  if (total>kDefaultRenderBudget) limits_.fill(total);
}
RenderBudget::Reservation::~Reservation() {budget->release(kind,bytes);}
void RenderBudget::Reservation::resize(std::size_t size) {budget->resize(*this,size);}
void RenderBudget::resize(Reservation& reservation,std::size_t bytes) {
  std::lock_guard lock(mutex_);
  const auto index=unsigned(reservation.kind);
  const auto old=reservation.bytes;
  if (bytes>old && bytes-old>limits_[index]-usage_[index])
    throw RenderBudgetExceeded{reservation.kind,bytes-old,usage_[index],limits_[index]};
  if (bytes>old && bytes-old>free_locked())
    throw RenderBudgetExceeded{RenderAllocation::count,bytes-old,used_,std::min(total_,cap_)};
  used_=used_-old+bytes;usage_[index]=usage_[index]-old+bytes;reservation.bytes=bytes;peak_=std::max(peak_,used_);
}
std::shared_ptr<RenderBudget::Reservation> RenderBudget::reserve(RenderAllocation kind,std::size_t bytes) {
  const auto index=unsigned(kind);
  std::lock_guard lock(mutex_);
  if (index>=classes) throw std::invalid_argument("Invalid render allocation class");
  if (bytes>limits_[index]-usage_[index]) throw RenderBudgetExceeded{kind,bytes,usage_[index],limits_[index]};
  if (bytes>free_locked()) throw RenderBudgetExceeded{RenderAllocation::count,bytes,used_,std::min(total_,cap_)};
  auto result = std::make_shared<Reservation>(shared_from_this(), kind, bytes);
  used_+=bytes;usage_[index]+=bytes;peak_=std::max(peak_,used_);
  return result;
}
void RenderBudget::release(RenderAllocation kind,std::size_t bytes) noexcept {
  std::lock_guard lock(mutex_);used_-=bytes;usage_[unsigned(kind)]-=bytes;
}
RenderBudget::Usage RenderBudget::usage() const {std::lock_guard lock(mutex_);return usage_;}
std::size_t RenderBudget::bytes() const {std::lock_guard lock(mutex_);return used_;}
std::size_t RenderBudget::peak_bytes() const {std::lock_guard lock(mutex_);return peak_;}
std::size_t RenderBudget::available(RenderAllocation kind) const {
  std::lock_guard lock(mutex_);
  return std::min(free_locked(),limits_.at(unsigned(kind))-usage_.at(unsigned(kind)));
}
std::size_t RenderBudget::free_locked() const noexcept {
  const auto total=std::min(total_,cap_);
  return used_<total ? total-used_ : 0;
}
std::size_t RenderBudget::total() const {std::lock_guard lock(mutex_);return std::min(total_,cap_);}
void RenderBudget::cap_total(std::size_t cap) {std::lock_guard lock(mutex_);cap_=cap;}
std::size_t RenderBudget::limit(RenderAllocation kind) const {
  std::lock_guard lock(mutex_);
  return std::min(std::min(total_,cap_),limits_.at(unsigned(kind)));
}
}
