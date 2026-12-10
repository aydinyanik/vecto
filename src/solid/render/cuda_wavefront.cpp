#include "vecto/platform/environment.hpp"
#include "cuda_wavefront.hpp"
#include "micro_displacement_job.hpp"
#include "runtime_files.hpp"
#include <optix_stubs.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace vecto::solid {
namespace {
// Records one queued path may emit before the queue has to narrow: a primary path emits
// one per participant its camera ray crosses, and that depth is small in most scenes.
// Sizing the arena per queued path lets a film trace through a queue as wide as the
// path budget; the fixed arena it replaces cut every film into tiles of a few ten
// thousand paths.
constexpr unsigned path_records=4;
constexpr std::size_t record_bytes=sizeof(PrimaryContribution)+sizeof(PrimaryReceiverContribution);
void launch(CUfunction function,unsigned threads,CUdeviceptr parameters,CUstream stream,
    std::string_view operation,unsigned block=128) {
  void* args[]{&parameters};
  cuda_check(cuda().cuLaunchKernel(function,(threads+block-1)/block,1,1,block,1,1,0,stream,args,nullptr),operation);
}
struct QueueProfile {
  std::array<CUevent,24> events{};
  float traversal{},shading{};
  std::size_t queries{};unsigned steps{};
  std::string lengths,times;
  ~QueueProfile() {for (auto event:events) if (event) cuda().cuEventDestroy(event);}
  void record(unsigned index,CUstream stream) {
    if (events[index]) cuda_check(cuda().cuEventRecord(events[index],stream));
  }
  void collect() {
    if (!events[0]) return;
    for (unsigned step=0;step<8;++step) {
      float traced{},shaded{};
      cuda_check(cuda().cuEventElapsedTime(&traced,events[step*3],events[step*3+1]));traversal+=traced;
      cuda_check(cuda().cuEventElapsedTime(&shaded,events[step*3+1],events[step*3+2]));shading+=shaded;
      char text[48];
      std::snprintf(text,sizeof(text)," %.3f/%.3f",double(traced),double(shaded));
      times+=text;
    }
  }
};
}
CudaWavefront::CudaWavefront(std::shared_ptr<RenderBudget> budget) {
  budget_=budget;
  for (auto* buffer:{&paths_,&queries_,&hits_,&counters_,&active_pixels_,&retry_items_,&contributions_,&receivers_,
      &slot_items_,&resolved_})
    buffer->account(budget,RenderAllocation::shared);
  const auto file=solid_runtime_path("solid_shading.fatbin");
  cuda_check(cuda().cuModuleLoad(&module_,file.string().c_str()));
  try {
    cuda_check(cuda().cuModuleGetFunction(&select_,module_,"solid_select"));
    cuda_check(cuda().cuModuleGetFunction(&begin_,module_,"solid_begin"));
    cuda_check(cuda().cuModuleGetFunction(&advance_,module_,"solid_advance"));
    cuda_check(cuda().cuModuleGetFunction(&finish_,module_,"solid_finish"));
    cuda_check(cuda().cuModuleGetFunction(&commit_samples_,module_,"solid_commit_samples"));
    cuda_check(cuda().cuModuleGetFunction(&utility_,module_,"solid_utility"));
    cuda_check(cuda().cuModuleGetFunction(&artwork_,module_,"solid_artwork"));
    cuda_check(cuda().cuModuleGetFunction(&artwork_level_,module_,"solid_artwork_level"));
    cuda_check(cuda().cuModuleGetFunction(&dice_triangles_,module_,"solid_dice_triangles"));
    cuda_check(cuda().cuModuleGetFunction(&displace_vertices_,module_,"solid_displace_vertices"));
    // Query the native shader's ABI once at module load. The host adapter neither
    // compiles OpenPBR nor assumes the device compiler's path-state layout.
    CUdeviceptr size_address{};std::size_t size_bytes{};
    cuda_check(cuda().cuModuleGetGlobal(&size_address,&size_bytes,module_,"solid_path_bytes"));
    std::uint64_t path_bytes{};
    if (size_bytes!=sizeof(path_bytes)) throw std::runtime_error("Invalid CUDA path-state ABI");
    cuda_check(cuda().cuMemcpyDtoH(&path_bytes,size_address,sizeof(path_bytes)));
    if (!path_bytes) throw std::runtime_error("Empty CUDA path-state ABI");
    path_bytes_=static_cast<std::size_t>(path_bytes);
    // A kernel file from another build (a rebuild under a running app) would read the
    // launch parameters with another layout and fault on the GPU; refuse it instead.
    std::uint64_t launch_bytes{};
    if (cuda().cuModuleGetGlobal(&size_address,&size_bytes,module_,"solid_launch_bytes")!=CUDA_SUCCESS ||
        size_bytes!=sizeof(launch_bytes))
      throw std::runtime_error("The CUDA kernel file is from another build; rebuild Vecto");
    cuda_check(cuda().cuMemcpyDtoH(&launch_bytes,size_address,sizeof(launch_bytes)));
    if (launch_bytes!=sizeof(LaunchParams))
      throw std::runtime_error("The CUDA kernel file is from another build; rebuild Vecto");
    luts_=std::make_unique<CudaOpenPbrLuts>(module_);
    fixed_reservation_=budget->reserve(RenderAllocation::shared,luts_->allocated_bytes()+queue_counter_count*sizeof(unsigned));
    void* pinned{};cuda_check(cuda().cuMemHostAlloc(&pinned,queue_counter_count*sizeof(unsigned),0));
    active_=static_cast<unsigned*>(pinned);
  } catch (...) {cuda().cuModuleUnload(module_);module_=nullptr;throw;}
}
CudaWavefront::~CudaWavefront() {
  luts_.reset();
  if (active_) cuda().cuMemFreeHost(active_);
  if (module_) cuda().cuModuleUnload(module_);
}
void CudaWavefront::resize(unsigned width,unsigned height) {
  active_pixels_.allocate(std::size_t(width)*height*sizeof(unsigned));
  // Initial retry storage for one sample per film pixel. Multi-sample primary
  // batches grow both lists to hold every pixel/sample item before tracing.
  retry_items_.allocate(2*std::size_t(width)*height*sizeof(unsigned));
  // Queue width changes throughput, never sample addresses. Keep room for the
  // primary arena within the same ledger as films and bodies.
  const auto owned=paths_.size+queries_.size+hits_.size+counters_.size+
      contributions_.size+receivers_.size+slot_items_.size+resolved_.size;
  const auto available=budget_->available(RenderAllocation::shared)+owned;
  // The execution queue must leave room for another layer's mesh/BLAS and for
  // scene edits; it is scratch, not an entitlement to the entire shared class.
  const std::size_t fixed=queue_counter_count*sizeof(unsigned)+(16ULL<<20);
  if (available<=fixed) throw RenderBudgetExceeded{};
  // Each queued path also owns its share of the primary arena, its slot's item and
  // one resolved sample of a multi-sample batch.
  const auto stride=2*path_bytes_+2*sizeof(RayQuery)+sizeof(Hit)+2*sizeof(unsigned)+path_records*record_bytes+
      sizeof(unsigned)+sizeof(ResolvedPrimarySample);
  const auto limit=std::min(std::size_t(1u<<20),(available-fixed)/stride);
  const auto wanted=std::min(std::size_t(width)*height,limit);
  if (!wanted) throw RenderBudgetExceeded{};
  // Replacing the queue costs tens of milliseconds, and a 3D Layer cropped by the view
  // gets a film of a new size on every pose of a drag. Keep a queue that fits the budget
  // and is not far wider than this film needs; a new one gets headroom for growth.
  if (capacity_>=wanted && capacity_<=limit && capacity_<=4*wanted) return;
  const auto count=static_cast<unsigned>(std::min(limit,2*wanted));
  paths_.reset();queries_.reset();hits_.reset();counters_.reset();
  contributions_.reset();receivers_.reset();slot_items_.reset();resolved_.reset();
  paths_.allocate(std::size_t(count)*2*path_bytes_);queries_.allocate(std::size_t(count)*2*sizeof(RayQuery));
  // Hits, then shade_order: shading slots, then the ended primary walks.
  hits_.allocate(std::size_t(count)*(sizeof(Hit)+2*sizeof(unsigned)));
  counters_.allocate(queue_counter_count*sizeof(unsigned));capacity_=count;primary_chunk_=0;
}
void CudaWavefront::configure(LaunchParams& params,unsigned instances) {
  params.paths=reinterpret_cast<void*>(paths_.data);
  params.queries=reinterpret_cast<RayQuery*>(queries_.data);
  params.hits=reinterpret_cast<Hit*>(hits_.data);
  params.shade_order=reinterpret_cast<unsigned*>(hits_.data+std::size_t(capacity_)*sizeof(Hit));
  params.counters=reinterpret_cast<unsigned*>(counters_.data);
  params.active_pixels=reinterpret_cast<unsigned*>(active_pixels_.data);
  params.path_count=static_cast<unsigned>(std::min<std::size_t>(std::size_t(params.width)*params.height,capacity_));
  if (params.primary) {
    const auto records=std::size_t(capacity_)*path_records;
    contributions_.allocate(records*sizeof(PrimaryContribution));
    receivers_.allocate(records*sizeof(PrimaryReceiverContribution));
    slot_items_.allocate(std::size_t(capacity_)*sizeof(unsigned));
    resolved_.allocate(std::size_t(capacity_)*sizeof(ResolvedPrimarySample));
    // A path emits at most one record per participant. A deeper crossing retries its
    // item in a narrower pass (trace_primary); the queue then stays narrower for this
    // scene's films.
    if (!primary_chunk_ || instances!=primary_instances_) {
      primary_instances_=instances;
      primary_chunk_=unsigned(std::min<std::size_t>(capacity_,records/std::clamp(instances,1u,path_records)));
    }
    params.contributions=reinterpret_cast<PrimaryContribution*>(contributions_.data);
    params.primary_receivers=reinterpret_cast<PrimaryReceiverContribution*>(receivers_.data);
    params.slot_items=reinterpret_cast<unsigned*>(slot_items_.data);
    params.resolved=reinterpret_cast<ResolvedPrimarySample*>(resolved_.data);
  }
}
// One batch of a primary film. Each pass keeps its queue full by path regeneration
// (solid_advance): a finished path resolves its item and its slot begins the next one,
// so only the pass's final paths run with a sparse queue. Items whose paths overflowed
// their arena share are traced again by a narrower pass with more records per path.
// When fewer pixels are active than the queue holds (small films, adaptive sampling's
// later samples), one batch traces up to p.primary_samples samples of each, so the
// sparse end of a pass is paid once for them all. Retained replay records hold one
// sample per pixel, so a film retaining them traces one sample per batch.
void CudaWavefront::trace_primary(LaunchParams p,CUdeviceptr parameters,CUstream stream,
    OptixPipeline pipeline,const std::array<OptixShaderBindingTable,2>& sbt) {
  cuda_check(cuda().cuMemsetD32Async(counters_.data+3*sizeof(unsigned),0,1,stream));
  launch(select_,p.width*p.height,parameters,stream,"solid_select (primary)");
  cuda_check(cuda().cuMemcpyDtoHAsync(active_,counters_.data,queue_counter_count*sizeof(unsigned),stream));
  cuda_check(cuda().cuStreamSynchronize(stream));
  const bool profile=vecto::platform::environment_set("VECTO_SOLID_QUEUE_PROFILE");
  const auto records=contributions_.size/sizeof(PrimaryContribution);
  const unsigned pixels=active_[3];
  const auto limit=p.replay_counts ? 1u : std::max(1u,p.primary_samples);
  p.primary_pixels=pixels;
  p.primary_samples=traced_samples_=pixels ? std::clamp(capacity_/pixels,1u,limit) : 1u;
  const auto retry_bytes = 2 * std::size_t(pixels) * p.primary_samples * sizeof(unsigned);
  if (retry_items_.size < retry_bytes) {
    retry_items_.allocate(retry_bytes);
  }
  auto* lists=reinterpret_cast<unsigned*>(retry_items_.data);
  p.primary_items=nullptr;
  p.retry_items=lists;
  unsigned width=primary_chunk_;
  bool narrowed=false;
  for (unsigned total=pixels*p.primary_samples;total;) {
    p.primary_count=total;p.path_count=std::min(width,total);
    p.primary_capacity=unsigned(records/p.path_count);
    cuda_check(cuda().cuMemcpyHtoDAsync(parameters,&p,sizeof(p),stream));
    launch(begin_,p.path_count,parameters,stream,"solid_begin (primary)");
    unsigned count=p.path_count,batches{};
    if(profile)std::fprintf(stderr,"[solid-primary] begin sample=%u region=%u pixels=%u samples=%u items=%u queue=%u capacity=%u\n",
        p.sample,p.primary_region,pixels,p.primary_samples,total,count,p.primary_capacity);
    do {
      for (unsigned step=0;step<8;++step) {
        unsigned incoming=step&1u;
        const auto status=optixLaunch(pipeline,stream,0,0,&sbt[incoming],count,1,1);
        if (status!=OPTIX_SUCCESS) throw std::runtime_error(std::string("OptiX primary traversal: ")+optixGetErrorName(status));
        void* args[]{&parameters,&incoming};
        cuda_check(cuda().cuLaunchKernel(finish_,(count+127)/128,1,1,128,1,1,0,stream,args,nullptr),"solid_finish");
        cuda_check(cuda().cuLaunchKernel(advance_,(count+127)/128,1,1,128,1,1,0,stream,args,nullptr),"solid_advance (primary)");
      }
      cuda_check(cuda().cuMemcpyDtoHAsync(active_,counters_.data,queue_counter_count*sizeof(unsigned),stream));
      cuda_check(cuda().cuStreamSynchronize(stream));
      count=active_[1]+active_[4];
      ++batches;
      if(profile && (!count || !(batches&(batches-1))))std::fprintf(stderr,
          "[solid-primary] batches=%u active=%u retries=%u\n",batches,count,active_[6]);
    } while (count);
    total=active_[6];
    if (!total) break;
    if (p.path_count==1) throw std::runtime_error("One pixel/sample exceeds the GPU 3D contribution budget; simplify overlapping objects");
    // Remember half the overflowing queue once per batch, so later batches overflow
    // less often; retry passes narrow further until their records fit.
    if (!narrowed) {primary_chunk_=std::max(1u,p.path_count/2);narrowed=true;}
    width=std::max(1u,p.path_count/2);
    // The retries become the next pass's items; the other half collects its retries.
    p.primary_items=p.retry_items;
    p.retry_items=p.retry_items==lists ? lists+retry_items_.size/(2*sizeof(unsigned)) : lists;
  }
  if (p.primary_samples>1) launch(commit_samples_,pixels,parameters,stream,"solid_commit_samples");
}
void CudaWavefront::trace(const LaunchParams& params,CUdeviceptr parameters,CUstream stream,
    OptixPipeline pipeline,const std::array<OptixShaderBindingTable,2>& sbt) {
  if (params.primary) {trace_primary(params,parameters,stream,pipeline,sbt);return;}
  traced_samples_=1;
  QueueProfile profile;
  // VECTO_SOLID_QUEUE_PROFILE=<sample> profiles that sample (0 includes first-use costs).
  if (const auto selected=vecto::platform::environment_value("VECTO_SOLID_QUEUE_PROFILE");
      selected && params.sample==unsigned(std::atoi(selected->c_str())))
    for (auto& event:profile.events) cuda_check(cuda().cuEventCreate(&event,CU_EVENT_DEFAULT));
  cuda_check(cuda().cuMemsetD32Async(counters_.data+3*sizeof(unsigned),0,1,stream));
  launch(select_,params.width*params.height,parameters,stream,"solid_select");
  launch(begin_,params.path_count,parameters,stream,"solid_begin");
  unsigned batches{},count=params.path_count;
  do {
    // Batch queue control rather than synchronizing every ray. Completion is
    // measured, never inferred from a bounce cap; long glass/SSS paths continue.
    for (unsigned step=0;step<8;++step) {
      unsigned incoming=step&1u;
      if (profile.events[0]) {
        // Profiling only: per-step queue lengths serialize the stream.
        cuda_check(cuda().cuMemcpyDtoHAsync(active_,counters_.data,queue_counter_count*sizeof(unsigned),stream));
        cuda_check(cuda().cuStreamSynchronize(stream));
        const auto paths=active_[1+incoming]+active_[4+incoming];
        if (paths) {
          profile.queries+=paths;++profile.steps;
          profile.lengths+=" "+std::to_string(paths);
        }
      }
      profile.record(step*3,stream);
      const auto result=optixLaunch(pipeline,stream,0,0,&sbt[incoming],count,1,1);
      if (result!=OPTIX_SUCCESS) throw std::runtime_error(std::string("OptiX traversal: ")+optixGetErrorName(result));
      profile.record(step*3+1,stream);
      void* args[]{&parameters,&incoming};
      cuda_check(cuda().cuLaunchKernel(advance_,(count+127)/128,1,1,128,1,1,0,stream,args,nullptr),"solid_advance");
      profile.record(step*3+2,stream);
    }
    cuda_check(cuda().cuMemcpyDtoHAsync(active_,counters_.data,queue_counter_count*sizeof(unsigned),stream));
    cuda_check(cuda().cuStreamSynchronize(stream));
    profile.collect();
    ++batches;
    count=active_[1]+active_[4];
  } while (count);
  if (!params.sample && vecto::platform::environment_set("VECTO_SOLID_STARTUP_TRACE"))
    std::fprintf(stderr,"[solid-startup] queue batches %u, counter readback %zu bytes\n",batches,
        std::size_t(batches)*queue_counter_count*sizeof(unsigned));
  if (profile.events[0])
    std::fprintf(stderr,"[solid-profile] traversal span %.3f ms, shading span %.3f ms, path state %zu bytes, "
        "%u steps, %zu queries for %u paths; queue lengths%s; step ms (traversal/shading)%s\n",
        double(profile.traversal),double(profile.shading),path_bytes_,
        profile.steps,profile.queries,params.width*params.height,profile.lengths.c_str(),profile.times.c_str());
}
void CudaWavefront::artwork(const ArtworkConversion& conversion,CUstream stream) const {
  auto parameters=conversion;
  void* args[]{&parameters};
  cuda_check(cuda().cuLaunchKernel(artwork_,(conversion.width+15)/16,(conversion.height+15)/16,1,16,16,1,0,stream,args,nullptr));
}
void CudaWavefront::artwork_level(const ArtworkLevel& level,CUstream stream) const {
  auto parameters=level;
  void* args[]{&parameters};
  const unsigned width=(level.width+1)/2,height=(level.height+1)/2;
  cuda_check(cuda().cuLaunchKernel(artwork_level_,(width+15)/16,(height+15)/16,1,16,16,1,0,stream,args,nullptr));
}
void CudaWavefront::dice_triangles(const MicroDisplacement& job,CUstream stream) const {
  if (!job.triangle_count) return;
  auto parameters=job;
  void* args[]{&parameters};
  constexpr unsigned block=128;
  cuda_check(cuda().cuLaunchKernel(dice_triangles_,(job.triangle_count+block-1)/block,1,1,block,1,1,0,stream,args,
      nullptr),"solid_dice_triangles");
}
void CudaWavefront::displace_vertices(const MicroDisplacement& job,CUstream stream) const {
  if (!job.vertex_count) return;
  auto parameters=job;
  void* args[]{&parameters};
  constexpr unsigned block=64;
  cuda_check(cuda().cuLaunchKernel(displace_vertices_,(job.vertex_count+block-1)/block,1,1,block,1,1,0,stream,args,
      nullptr),"solid_displace_vertices");
}
void CudaWavefront::utility(const LaunchParams& params,CUdeviceptr parameters,CUstream stream) {
  launch(utility_,params.width*params.height,parameters,stream,"solid_utility");
}
std::size_t CudaWavefront::allocated_bytes() const {
  return paths_.size+queries_.size+hits_.size+counters_.size+active_pixels_.size+retry_items_.size+
      contributions_.size+receivers_.size+slot_items_.size+resolved_.size+luts_->allocated_bytes();
}
}
