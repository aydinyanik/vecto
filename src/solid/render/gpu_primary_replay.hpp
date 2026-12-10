#pragma once
#include "cuda_buffer.hpp"
#include "optix_launch.hpp"
#include "render_budget.hpp"

namespace vecto::solid {
// Dense bounded admission permits device-only replay without host record counts.
struct GpuPrimaryReplay final {
  std::shared_ptr<RenderBudget::Reservation> reservation;
  Buffer records,receivers,counts;
  unsigned capacity{};
  GpuPrimaryReplay(unsigned pixels,unsigned slots,const std::shared_ptr<RenderBudget>&,CUstream);
  void bind(LaunchParams&) const;
};
}
