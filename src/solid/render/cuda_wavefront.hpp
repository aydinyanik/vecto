#pragma once
#include "cuda_buffer.hpp"
#include "cuda_openpbr_luts.hpp"
#include "optix_launch.hpp"
#include "artwork_conversion.hpp"
#include <array>
#include <memory>

namespace vecto::solid {
struct MicroDisplacement;
// Native CUDA shading and OptiX traversal, dispatched in short GPU-only batches.
// Pinned queue counters end each batch; path, convergence and film data stay on GPU.
class CudaWavefront {
 public:
  explicit CudaWavefront(std::shared_ptr<RenderBudget>);
  ~CudaWavefront();
  CudaWavefront(const CudaWavefront&)=delete;
  CudaWavefront& operator=(const CudaWavefront&)=delete;
  void resize(unsigned width,unsigned height);
  // `instances` bounds the records one primary path can emit (one per participant).
  void configure(LaunchParams& params,unsigned instances);
  // A primary film traces up to params.primary_samples samples (see traced_samples()).
  void trace(const LaunchParams& params,CUdeviceptr parameters,CUstream stream,
      OptixPipeline pipeline,const std::array<OptixShaderBindingTable,2>& sbt);
  void utility(const LaunchParams& params,CUdeviceptr parameters,CUstream stream);
  // Presenter artwork conversion (artwork_conversion.hpp, cuda_artwork.cpp).
  void artwork(const ArtworkConversion&,CUstream stream) const;
  void artwork_level(const ArtworkLevel&,CUstream stream) const;
  // Displacement (SG-007, micro_displacement.hpp): the micro-triangles of a diced mesh from its
  // plan, and its displaced micro-vertices. `job` addresses the device memory to fill.
  void dice_triangles(const MicroDisplacement& job,CUstream stream) const;
  void displace_vertices(const MicroDisplacement& job,CUstream stream) const;
  std::size_t allocated_bytes() const;
  unsigned active_pixels() const {return active_[3];}
  unsigned traced_samples() const {return traced_samples_;}
 private:
  CUmodule module_{};
  CUfunction select_{},begin_{},advance_{},finish_{},utility_{},artwork_{},artwork_level_{},commit_samples_{};
  CUfunction dice_triangles_{},displace_vertices_{};
  Buffer paths_,queries_,hits_,counters_,active_pixels_,retry_items_;
  Buffer contributions_,receivers_,slot_items_,resolved_;
  void trace_primary(LaunchParams,CUdeviceptr,CUstream,OptixPipeline,const std::array<OptixShaderBindingTable,2>&);
  std::size_t path_bytes_{};
  // The widest primary queue whose paths have not overflowed their share of the arena,
  // for scenes of `primary_instances_` instances; zero until configured.
  unsigned capacity_{},primary_chunk_{},primary_instances_{},traced_samples_{1};
  unsigned* active_{};
  std::unique_ptr<CudaOpenPbrLuts> luts_;
  std::shared_ptr<RenderBudget::Reservation> fixed_reservation_;
  std::shared_ptr<RenderBudget> budget_;
};
}
