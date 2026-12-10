#include "gpu_primary_replay.hpp"
#include "primary_replay.hpp"
#include <algorithm>
#include <limits>
namespace vecto::solid {
GpuPrimaryReplay::GpuPrimaryReplay(unsigned pixels,unsigned slots,const std::shared_ptr<RenderBudget>& budget,CUstream stream)
    : capacity(std::max(1u,slots)) {
  reservation=budget->reserve(RenderAllocation::replay,primary_replay_bytes(pixels,capacity));
  records.allocate(std::size_t(pixels)*capacity*sizeof(PrimaryContribution));
  receivers.allocate(std::size_t(pixels)*capacity*sizeof(PrimaryReceiverContribution));
  counts.allocate(std::size_t(pixels)*3*sizeof(unsigned));
  cuda_check(cuda().cuMemsetD32Async(counts.data,0,std::size_t(pixels)*3,stream));
}
void GpuPrimaryReplay::bind(LaunchParams& params) const {
  params.replay_records=reinterpret_cast<PrimaryContribution*>(records.data);
  params.replay_receivers=reinterpret_cast<PrimaryReceiverContribution*>(receivers.data);
  params.replay_counts=reinterpret_cast<unsigned*>(counts.data);params.replay_capacity=capacity;
}
}
