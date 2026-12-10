#include "vecto/platform/environment.hpp"
#include "render.hpp"
#include "optix_state.hpp"
#include "optix_launch.hpp"
#include "scene_validation.hpp"
#include "cuda_wavefront.hpp"
#include "cuda_artwork.hpp"
#include "external_handle.hpp"
#include "runtime_files.hpp"
#include "interaction_quality.hpp"
#include "catcher_composite.hpp"
#include "primary_composition.hpp"
#include "primary_replay.hpp"
#include "preview_memory.hpp"
#include <optix_function_table_definition.h>
#include <optix_stubs.h>
#include <optix_stack_size.h>
#include <algorithm>
#include <array>
#include <utility>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace vecto::solid {
namespace {
void initialize_optix() {
  // One process-wide function table, shared by simultaneous reference renderers.
  // Repeated hot device switches must not acquire another library handle.
  struct Runtime {
    void* handle{};
    Runtime() { optix_check(optixInitWithHandle(&handle)); }
    ~Runtime() { if (handle) optixUninitWithHandle(handle); }
  };
  static Runtime runtime;
}
void compile_module(OptixDeviceContext context,const OptixModuleCompileOptions& options,
    const OptixPipelineCompileOptions& pipeline,const std::string& source,OptixModule& module) {
  // Keep input and compiler feedback alive until every active task has joined.
  char log[8192]{};std::size_t log_size=sizeof(log);
  OptixTask first{};
  auto result=optixModuleCreateWithTasks(context,&options,&pipeline,source.data(),source.size(),
      log,&log_size,&module,&first);
  std::array<OptixTask,32> initial{};unsigned initial_count{};
  if (result==OPTIX_SUCCESS && first)
    result=optixTaskExecute(first,initial.data(),unsigned(initial.size()),&initial_count);
  if (result!=OPTIX_SUCCESS) throw std::runtime_error(std::string("OptiX module: ")+log);
  // A cache hit can finish in the first task without creating a worker team.
  if (initial_count) {
    std::vector<OptixTask> pending(initial.begin(),initial.begin()+initial_count);
    std::mutex mutex;std::condition_variable changed;
    unsigned running{};std::exception_ptr failure;
    auto work=[&] {
      for (;;) {
        OptixTask task{};
        {
          std::unique_lock lock(mutex);
          changed.wait(lock,[&] { return result!=OPTIX_SUCCESS || failure || !pending.empty() || !running; });
          if (result!=OPTIX_SUCCESS || failure || pending.empty()) return;
          task=pending.back();pending.pop_back();++running;
        }
        std::array<OptixTask,32> children{};unsigned count{};
        const auto status=optixTaskExecute(task,children.data(),unsigned(children.size()),&count);
        {
          std::lock_guard lock(mutex);
          --running;
          if (status!=OPTIX_SUCCESS) result=status;
          else if (result==OPTIX_SUCCESS && !failure) {
            try { pending.insert(pending.end(),children.begin(),children.begin()+count); }
            catch (...) { failure=std::current_exception(); }
          }
        }
        changed.notify_all();
      }
    };
    const auto budget=std::max(1u,std::thread::hardware_concurrency());
    std::vector<std::jthread> workers;
    workers.reserve(budget-1);
    for (unsigned n=1;n<budget;++n) workers.emplace_back(work);
    work();workers.clear();
    if (failure) std::rethrow_exception(failure);
    if (result!=OPTIX_SUCCESS) throw std::runtime_error(std::string("OptiX module: ")+log);
  }
  OptixModuleCompileState state{};
  optix_check(optixModuleGetCompilationState(module,&state));
  if (state!=OPTIX_MODULE_COMPILE_STATE_COMPLETED)
    throw std::runtime_error(std::string("Incomplete OptiX module compilation: ")+log);
}
struct alignas(OPTIX_SBT_RECORD_ALIGNMENT) Record {
  char header[OPTIX_SBT_RECORD_HEADER_SIZE];
  RaygenData data{};
};
static_assert(offsetof(Record,data)==OPTIX_SBT_RECORD_HEADER_SIZE);

}


GpuRenderer::GpuRenderer(const Scene& scene, unsigned width, unsigned height,
    std::optional<std::array<unsigned char,16>> preferred_uuid) : impl_(std::make_unique<Impl>()) {
  auto previous=std::chrono::steady_clock::now();
  const bool trace=vecto::platform::environment_set("VECTO_SOLID_STARTUP_TRACE");
  const auto stage=[&](const char* name) {
    const auto now=std::chrono::steady_clock::now();
    if (trace) std::fprintf(stderr,"[solid-startup] %s %.3f ms\n",name,
        std::chrono::duration<double,std::milli>(now-previous).count());
    previous=now;
  };
  if (!width || !height) throw std::runtime_error("Invalid GPU film dimensions");
  if (vecto::platform::environment_value("VECTO_SOLID_DISABLE_NVIDIA")==std::optional<std::string>("1"))
    throw std::runtime_error("NVIDIA disabled by VECTO_SOLID_DISABLE_NVIDIA=1");
  validate_scene(scene);
  auto& i=*impl_;
  cuda_check(cuda().cuInit(0));
  // Prefer the device whose UUID the presenter's Vulkan device reports.
  int devices{}; cuda_check(cuda().cuDeviceGetCount(&devices));
  if (devices<1) throw std::runtime_error("No CUDA device");
  CUdevice device{}; cuda_check(cuda().cuDeviceGet(&device,0));
  if (preferred_uuid) for (int n=0;n<devices;++n) {
    CUdevice candidate{}; CUuuid uuid{};
    cuda_check(cuda().cuDeviceGet(&candidate,n)); cuda_check(cuda().cuDeviceGetUuid(&uuid,candidate));
    if (std::equal(preferred_uuid->begin(),preferred_uuid->end(),reinterpret_cast<const unsigned char*>(uuid.bytes))) {
      device=candidate;break;
    }
  }
  CUuuid uuid{}; cuda_check(cuda().cuDeviceGetUuid(&uuid,device));
  std::copy_n(reinterpret_cast<const unsigned char*>(uuid.bytes),16,i.uuid.begin());
  char name[256]{}; cuda_check(cuda().cuDeviceGetName(name,sizeof(name),device)); i.name=name;
  CUctxCreateParams create{};
  cuda_check(cuda().cuCtxCreate(&i.context,&create,CU_CTX_SCHED_BLOCKING_SYNC,device));
  // Sampling yields to every other GPU client; presentation copies take precedence.
  int least{},greatest{}; cuda_check(cuda().cuCtxGetStreamPriorityRange(&least,&greatest));
  cuda_check(cuda().cuStreamCreateWithPriority(&i.stream,CU_STREAM_NON_BLOCKING,least));
  cuda_check(cuda().cuEventCreate(&i.start,CU_EVENT_DEFAULT));
  cuda_check(cuda().cuEventCreate(&i.finished,CU_EVENT_DEFAULT));
  cuda_check(cuda().cuStreamCreateWithPriority(&i.presentation_stream,CU_STREAM_NON_BLOCKING,greatest));
  for (auto& event:i.published) cuda_check(cuda().cuEventCreate(&event,CU_EVENT_DISABLE_TIMING));
  for (auto& event:i.presented) cuda_check(cuda().cuEventCreate(&event,CU_EVENT_DISABLE_TIMING));
  stage("cuda_context");
  initialize_optix();
  OptixDeviceContextOptions options{};
  if (vecto::platform::environment_set("VECTO_SOLID_GPU_VALIDATE")) {
    options.validationMode=OPTIX_DEVICE_CONTEXT_VALIDATION_MODE_ALL;
    options.logCallbackLevel=4;
    options.logCallbackFunction=[](unsigned level,const char* tag,const char* message,void*) {
      std::fprintf(stderr,"[solid-optix:%u:%s] %s\n",level,tag,message);
    };
  }
  optix_check(optixDeviceContextCreate(i.context,&options,&i.optix));
  stage("optix_context");
  const auto ptx_path=solid_runtime_path("solid_kernel.ptx");
  std::ifstream file(ptx_path,std::ios::binary);
  if (!file) throw std::runtime_error("Missing solid renderer PTX: "+ptx_path.string());
  const std::string ptx((std::istreambuf_iterator<char>(file)),{});
  stage("read_kernel");
  OptixModuleCompileOptions module_options{};
  module_options.optLevel=OPTIX_COMPILE_OPTIMIZATION_DEFAULT;
  module_options.debugLevel=OPTIX_COMPILE_DEBUG_LEVEL_NONE;
  OptixPipelineCompileOptions pipeline_options{};
  pipeline_options.traversableGraphFlags=OPTIX_TRAVERSABLE_GRAPH_FLAG_ALLOW_SINGLE_LEVEL_INSTANCING;
  pipeline_options.numPayloadValues=7;
  pipeline_options.numAttributeValues=2;
  // Every mesh is triangles, diced meshes included (SG-007 displacement, gpu_displacement.cpp).
  pipeline_options.usesPrimitiveTypeFlags=static_cast<unsigned>(OPTIX_PRIMITIVE_TYPE_FLAGS_TRIANGLE);
  compile_module(i.optix,module_options,pipeline_options,ptx,i.module);
  stage("module_compile");
  OptixProgramGroupOptions group_options{};
  OptixProgramGroupDesc desc{};
  desc.kind=OPTIX_PROGRAM_GROUP_KIND_RAYGEN;
  desc.raygen.module=i.module; desc.raygen.entryFunctionName="__raygen__solid";
  optix_check(optixProgramGroupCreate(i.optix,&desc,1,&group_options,nullptr,nullptr,&i.raygen));
  desc={}; desc.kind=OPTIX_PROGRAM_GROUP_KIND_MISS;
  desc.miss.module=i.module; desc.miss.entryFunctionName="__miss__solid";
  optix_check(optixProgramGroupCreate(i.optix,&desc,1,&group_options,nullptr,nullptr,&i.miss));
  desc.miss.entryFunctionName="__miss__shadow";
  optix_check(optixProgramGroupCreate(i.optix,&desc,1,&group_options,nullptr,nullptr,&i.shadow_miss));
  desc={}; desc.kind=OPTIX_PROGRAM_GROUP_KIND_HITGROUP;
  desc.hitgroup.moduleCH=i.module; desc.hitgroup.entryFunctionNameCH="__closesthit__solid";
  desc.hitgroup.moduleAH=i.module; desc.hitgroup.entryFunctionNameAH="__anyhit__primary";
  optix_check(optixProgramGroupCreate(i.optix,&desc,1,&group_options,nullptr,nullptr,&i.hit));
  stage("program_groups");
  const OptixProgramGroup groups[]{i.raygen,i.miss,i.shadow_miss,i.hit};
  OptixPipelineLinkOptions link{}; link.maxTraceDepth=1;
  optix_check(optixPipelineCreate(i.optix,&pipeline_options,&link,groups,4,nullptr,nullptr,&i.pipeline));
  OptixStackSizes stack{};
  for (auto group : groups) optix_check(optixUtilAccumulateStackSizes(group,&stack,i.pipeline));
  unsigned traversal{},state{},continuation{};
  optix_check(optixUtilComputeStackSizes(&stack,1,0,0,&traversal,&state,&continuation));
  optix_check(optixPipelineSetStackSize(i.pipeline,traversal,state,continuation,2));
  stage("pipeline_link");
  if (scene.budget) i.budget=scene.budget;
  i.shading=std::make_unique<CudaWavefront>(i.budget);
  i.parameters.account(i.budget,RenderAllocation::shared);i.records.account(i.budget,RenderAllocation::shared);
  for (auto& slot:i.staging) slot.account(i.budget,RenderAllocation::staging);
  for (auto* buffer:{&i.denoiser_state,&i.denoiser_scratch,&i.average_color}) buffer->account(i.budget,RenderAllocation::films);
  stage("native_shading");
  i.parameters.allocate(sizeof(LaunchParams));
  // Two raygen records (queue parity), two miss records, then the triangle hit group.
  Record records[5]{};
  for (unsigned n=0;n<2;++n)
    records[n].data={reinterpret_cast<const LaunchParams*>(i.parameters.data),n};
  records[4].data={reinterpret_cast<const LaunchParams*>(i.parameters.data),0};
  for (unsigned n=0;n<5;++n) optix_check(optixSbtRecordPackHeader(groups[n<2 ? 0 : n-1],&records[n]));
  i.records.allocate(sizeof(records),records);
  for (unsigned n=0;n<2;++n) {
    auto& sbt=i.sbt[n];sbt.raygenRecord=i.records.data+n*sizeof(Record);
    sbt.missRecordBase=i.records.data+2*sizeof(Record);sbt.missRecordCount=2;sbt.missRecordStrideInBytes=sizeof(Record);
    sbt.hitgroupRecordBase=i.records.data+4*sizeof(Record);sbt.hitgroupRecordCount=1;sbt.hitgroupRecordStrideInBytes=sizeof(Record);
  }
  update_scene(scene);
  stage("scene_upload");
  i.params.meshes=reinterpret_cast<MeshView*>(i.mesh_views.data);
  i.params.instances=reinterpret_cast<Instance*>(i.instances.data);
  i.params.materials=reinterpret_cast<Material*>(i.materials.data);
  i.params.shader_words=reinterpret_cast<const std::uint32_t*>(i.shader_words.data);
  i.params.shader_pool=reinterpret_cast<const float*>(i.shader_pool.data);
  i.params.shader_maps=reinterpret_cast<const SurfaceMap*>(i.shader_maps.data);
  // Persistent, strided FLOAT3 guides and scene-linear FLOAT4 beauty. OptiX 9's
  // AOV model takes world-space normals; alpha is copied, never filtered.
  static_assert(sizeof(Vec3)==12 && sizeof(DenoiserGuide)==24 && sizeof(Pixel)==16);
  static_assert(offsetof(DenoiserGuide,normal)==12);
  OptixDenoiserOptions denoiser_options{};
  denoiser_options.guideAlbedo=1; denoiser_options.guideNormal=1;
  denoiser_options.denoiseAlpha=OPTIX_DENOISER_ALPHA_MODE_COPY;
  optix_check(optixDenoiserCreate(i.optix,OPTIX_DENOISER_MODEL_KIND_AOV,&denoiser_options,&i.denoiser));
  resize(width,height);
  stage("film_and_denoiser");
}
GpuRenderer::~GpuRenderer() = default;
void GpuRenderer::resize(unsigned width,unsigned height,bool denoise) {
  if (!width || !height) throw std::runtime_error("Invalid GPU film dimensions");
  auto& i=*impl_;
  if (width==i.capacity_width && height==i.capacity_height && denoise==i.denoise) return;
  i.current();cuda_check(cuda().cuStreamSynchronize(i.stream));
  const auto pixels=std::size_t(width)*height;
  for (auto* buffer:{&i.film,&i.receiver,&i.display,&i.sample_counts,&i.moments,&i.artwork_film,
      &i.positive_residual,&i.guide_film,&i.guides,&i.denoiser_input,&i.denoised,&i.denoised_receiver})
    buffer->account(i.budget,RenderAllocation::films);
  i.replay.clear();i.replay_complete=true;i.resolved_prefix=i.source.primary;
  i.shading->resize(width,height);
  i.film.allocate(pixels*sizeof(Pixel));
  i.sample_counts.allocate(pixels*sizeof(unsigned));i.moments.reset();
  i.display.allocate(pixels*sizeof(DisplayPixel));
  // Guides and filter images exist only for denoised films; without them the
  // kernels skip the guide pass and nothing filter-sized is allocated.
  i.denoise=denoise;
  i.guide_film.allocate(denoise ? pixels*sizeof(DenoiserGuide) : 0);
  i.guides.allocate(denoise ? pixels*sizeof(DenoiserGuide) : 0);
  i.denoiser_input.allocate(denoise ? pixels*sizeof(Pixel) : 0);
  i.denoised.allocate(denoise ? pixels*sizeof(Pixel) : 0);
  i.params.film=reinterpret_cast<Pixel*>(i.film.data);
  i.params.sample_counts=reinterpret_cast<unsigned*>(i.sample_counts.data);
  i.params.moments=nullptr;
  i.params.display=reinterpret_cast<DisplayPixel*>(i.display.data);
  i.params.guide_film=reinterpret_cast<DenoiserGuide*>(i.guide_film.data);
  i.params.guides=reinterpret_cast<DenoiserGuide*>(i.guides.data);
  i.params.denoiser_input=reinterpret_cast<Pixel*>(i.denoiser_input.data);
  i.params.denoised=reinterpret_cast<Pixel*>(i.denoised.data);
  // Receiver passes exist only for catcher films (allocated by batch()).
  i.receiver.reset();i.denoised_receiver.reset();
  i.params.receiver=nullptr;i.params.denoised_receiver=nullptr;
  i.capacity_width=width;i.capacity_height=height;
  i.params.width=width;i.params.height=height;i.params.resolution_divisor=1;
  i.samples=0;i.denoised_valid=false;
  i.pixel_samples=0;i.sampling_progress={};
  if (denoise) i.reserve_denoiser();
  else {
    // The shared workspace is re-reserved on demand by the next denoised film.
    i.denoiser_state.reset();i.denoiser_scratch.reset();i.average_color.reset();
    i.denoiser_width=0;i.denoiser_height=0;
  }
}
// Expects an idle stream: reallocation frees state and scratch that queued filters may still read.
void GpuRenderer::Impl::reserve_denoiser() {
  const auto width=capacity_width,height=capacity_height;
  if (width==denoiser_width && height==denoiser_height) return;
  OptixDenoiserSizes sizes{};
  optix_check(optixDenoiserComputeMemoryResources(denoiser,width,height,&sizes));
  denoiser_width=0;denoiser_height=0; // Cleared first so a throwing allocation or setup never leaves stale dims valid.
  denoiser_state.allocate(sizes.stateSizeInBytes);
  denoiser_scratch.allocate(std::max(sizes.withoutOverlapScratchSizeInBytes,sizes.computeAverageColorSizeInBytes));
  average_color.allocate(3*sizeof(float));
  optix_check(optixDenoiserSetup(denoiser,stream,width,height,
      denoiser_state.data,denoiser_state.size,denoiser_scratch.data,denoiser_scratch.size));
  denoiser_width=width;denoiser_height=height;
}
unsigned GpuRenderer::batch(const RayCamera& camera, unsigned sample, unsigned resolution_divisor,AdaptiveSampling sampling,
    unsigned sample_limit) {
  auto& i=*impl_;
  if (!sample_limit) throw std::runtime_error("A batch traces at least one sample");
  if (!(sampling.noise_threshold>=0 && sampling.noise_threshold<=1) || sampling.min_samples<2)
    throw std::runtime_error("Invalid adaptive sampling settings");
  if (resolution_divisor!=1 && resolution_divisor!=2 && resolution_divisor!=4)
    throw std::runtime_error("Invalid preview resolution divisor");
  const auto [width,height]=preview_dimensions(i.capacity_width,i.capacity_height,resolution_divisor);
  if (sample && (!i.samples || width!=i.params.width || height!=i.params.height))
    throw std::runtime_error("Resolution changes must restart accumulation");
  if (sample && sampling!=i.params.sampling) throw std::runtime_error("Sampling changes must restart accumulation");
  const auto output=i.params.primary ? PreviewOutput::beauty : scene_output(i.source_instances);
  if (sample && output!=i.params.output) throw std::runtime_error("Catcher changes must restart accumulation");
  i.current(); i.params.camera=camera; i.params.sample=sample; i.params.output=output;
  // Displacement (SG-007): a restarted film dices for its camera, or keeps the current dicing
  // while a new one is planned (refresh_displacement swaps it in later).
  if (!sample) i.dice(camera,false);
  if (!sample) {
    i.samples=0; // A restart that fails below must not leave the old film's count valid.
    // The artwork film and positive residual only feed the primary denoise passes.
    const auto primary_bytes=i.params.primary && i.denoise ? std::size_t(width)*height*sizeof(Pixel) : 0;
    i.artwork_film.allocate(primary_bytes);i.positive_residual.allocate(primary_bytes);
    i.params.artwork_film=reinterpret_cast<Pixel*>(i.artwork_film.data);
    i.params.positive_residual=reinterpret_cast<Pixel*>(i.positive_residual.data);
    i.pixel_samples=0;
    const auto pixels=output==PreviewOutput::catcher ? std::size_t(i.capacity_width)*i.capacity_height : 0;
    i.receiver.allocate(pixels*sizeof(ReceiverLighting));
    i.denoised_receiver.allocate(i.denoise ? pixels*sizeof(ReceiverEstimate) : 0);
    i.params.receiver=reinterpret_cast<ReceiverLighting*>(i.receiver.data);
    i.params.denoised_receiver=reinterpret_cast<ReceiverEstimate*>(i.denoised_receiver.data);
    if (sampling.noise_threshold>0) i.moments.allocate(std::size_t(width)*height*sizeof(AdaptiveMoments));
    else i.moments.reset();
    i.params.moments=reinterpret_cast<AdaptiveMoments*>(i.moments.data);
  }
  i.params.sampling=sampling;
  i.params.width=width; i.params.height=height; i.params.resolution_divisor=resolution_divisor;
  i.denoised_valid=false;
  i.params.primary_samples=sample_limit;
  i.params.replay_counts=nullptr;
  if (!sample) {i.replay.clear();i.replay_complete=true;}
  if (i.source.primary && i.source.retain_primary_transport && i.replay_complete) {
    const auto bytes=primary_replay_bytes(width*height,i.primary_slots);
    if (bytes>kFilmReplayBytes/(i.replay.size()+1)) {i.replay.clear();i.replay_complete=false;}
    else try {
      i.replay.emplace_back(width*height,i.primary_slots,i.budget,i.stream);
      i.replay.back().bind(i.params);
    } catch (const RenderBudgetExceeded&) {i.replay.clear();i.replay_complete=false;}
  }
  cuda_check(cuda().cuEventRecord(i.start,i.stream));
  i.launch(KernelPass::trace);
  cuda_check(cuda().cuEventRecord(i.finished,i.stream));
  cuda_check(cuda().cuEventSynchronize(i.finished));
  cuda_check(cuda().cuEventElapsedTime(&i.elapsed,i.start,i.finished));
  const auto traced=i.shading->traced_samples();
  i.samples=sample+traced;
  const auto active=i.shading->active_pixels();
  i.pixel_samples+=std::size_t(active)*traced;
  i.sampling_progress={active,double(i.pixel_samples)/(std::size_t(width)*height)};
  return traced;
}
SamplingProgress GpuRenderer::sampling_progress() const {return impl_->sampling_progress;}
double GpuRenderer::denoise() {
  auto& i=*impl_; i.current();
  if (!i.samples) throw std::runtime_error("Denoising requires completed samples");
  if (!i.denoise) throw std::runtime_error("This film was started without denoising");
  if (i.denoiser_width!=i.capacity_width || i.denoiser_height!=i.capacity_height) {
    cuda_check(cuda().cuStreamSynchronize(i.stream));i.reserve_denoiser(); // A restored film of another size, or a failed earlier reservation.
  }
  cuda_check(cuda().cuEventRecord(i.start,i.stream));
  OptixDenoiserGuideLayer guide{};
  guide.albedo=i.image(i.guides.data,sizeof(DenoiserGuide),OPTIX_PIXEL_FORMAT_FLOAT3);
  guide.normal=i.image(i.guides.data+offsetof(DenoiserGuide,normal),sizeof(DenoiserGuide),OPTIX_PIXEL_FORMAT_FLOAT3);
  OptixDenoiserLayer layer{};
  layer.input=i.image(i.denoiser_input.data,sizeof(Pixel),OPTIX_PIXEL_FORMAT_FLOAT4);
  layer.output=i.image(i.denoised.data,sizeof(Pixel),OPTIX_PIXEL_FORMAT_FLOAT4);
  layer.type=OPTIX_DENOISER_AOV_TYPE_BEAUTY;
  OptixDenoiserParams params{}; params.hdrAverageColor=i.average_color.data;
  // Filter the covered samples' colour; coverage alpha is copied (ALPHA_MODE_COPY).
  // Catcher films filter both positive receiver estimates too; the shadow ratio and
  // added light are formed afterwards. The passes reuse the same scratch and input.
  const std::array<unsigned,3> passes=i.params.primary ? std::array<unsigned,3>{0,1,2} : std::array<unsigned,3>{1,2,0};
  for (const unsigned pass : passes) {
    if (i.params.primary ? pass==2 : (pass && i.params.output!=PreviewOutput::catcher)) continue;
    i.params.denoise_layer=pass;
    i.launch(KernelPass::prepare_denoise);
    optix_check(optixDenoiserComputeAverageColor(i.denoiser,i.stream,&layer.input,i.average_color.data,
                                              i.denoiser_scratch.data,i.denoiser_scratch.size));
    optix_check(optixDenoiserInvoke(i.denoiser,i.stream,&params,i.denoiser_state.data,i.denoiser_state.size,
                                  &guide,&layer,1,0,0,i.denoiser_scratch.data,i.denoiser_scratch.size));
    if (i.params.primary) {if (!pass) i.launch(KernelPass::store_primary_positive);}
    else if (pass) i.launch(KernelPass::store_receiver_denoised);
  }
  i.launch(KernelPass::display_denoised);
  cuda_check(cuda().cuEventRecord(i.finished,i.stream));
  cuda_check(cuda().cuEventSynchronize(i.finished));
  float elapsed{}; cuda_check(cuda().cuEventElapsedTime(&elapsed,i.start,i.finished));
  i.denoised_valid=true;
  return elapsed;
}
void GpuRenderer::publish() {
  auto& i=*impl_; i.current();
  const auto slot=i.latest_slot==0 ? 1u : 0u;
  const auto bytes=std::size_t(i.params.width)*i.params.height*sizeof(DisplayPixel);
  if (i.staging[slot].size!=bytes) {
    // Publication and presentation share the render worker; the slot's last
    // presentation copy must finish before its storage is freed.
    cuda_check(cuda().cuStreamSynchronize(i.presentation_stream));
    i.staging[slot].allocate(bytes);
  }
  cuda_check(cuda().cuStreamWaitEvent(i.stream,i.presented[slot],0));
  cuda_check(cuda().cuMemcpyDtoDAsync(i.staging[slot].data,i.display.data,bytes,i.stream));
  cuda_check(cuda().cuEventRecord(i.published[slot],i.stream));
  i.staged_size[slot]={i.params.width,i.params.height};i.latest_slot=slot;
}
std::pair<unsigned,unsigned> GpuRenderer::present_into(CUarray target,unsigned target_width,unsigned target_height,
    CUexternalSemaphore wait,CUexternalSemaphore signal) {
  auto& i=*impl_; i.current();
  if (i.latest_slot>1) throw std::runtime_error("No published GPU frame to present");
  const auto slot=i.latest_slot;
  const auto [width,height]=i.staged_size[slot];
  if (!target || target_width<width || target_height<height) throw std::runtime_error("Presentation image too small");
  cuda_check(cuda().cuStreamWaitEvent(i.presentation_stream,i.published[slot],0));
  if (wait) {
    CUDA_EXTERNAL_SEMAPHORE_WAIT_PARAMS parameters{};
    cuda_check(cuda().cuWaitExternalSemaphoresAsync(&wait,&parameters,1,i.presentation_stream));
  }
  CUDA_MEMCPY2D copy{};
  copy.srcMemoryType=CU_MEMORYTYPE_DEVICE;copy.srcDevice=i.staging[slot].data;copy.srcPitch=width*sizeof(DisplayPixel);
  copy.dstMemoryType=CU_MEMORYTYPE_ARRAY;copy.dstArray=target;
  copy.WidthInBytes=width*sizeof(DisplayPixel);copy.Height=height;
  cuda_check(cuda().cuMemcpy2DAsync(&copy,i.presentation_stream));
  cuda_check(cuda().cuEventRecord(i.presented[slot],i.presentation_stream));
  if (signal) {
    CUDA_EXTERNAL_SEMAPHORE_SIGNAL_PARAMS parameters{};
    cuda_check(cuda().cuSignalExternalSemaphoresAsync(&signal,&parameters,1,i.presentation_stream));
  } else cuda_check(cuda().cuStreamSynchronize(i.presentation_stream));
  return {width,height};
}
std::pair<unsigned,unsigned> GpuRenderer::published_size() const {
  const auto& i=*impl_;
  return i.latest_slot>1 ? std::pair<unsigned,unsigned>{} : i.staged_size[i.latest_slot];
}
std::pair<unsigned,unsigned> GpuRenderer::present_host(std::vector<DisplayPixel>& pixels) {
  auto& i=*impl_; i.current();
  if (i.latest_slot>1) throw std::runtime_error("No published GPU frame to present");
  const auto slot=i.latest_slot;
  const auto [width,height]=i.staged_size[slot];
  pixels.resize(std::size_t(width)*height);
  cuda_check(cuda().cuStreamWaitEvent(i.presentation_stream,i.published[slot],0));
  cuda_check(cuda().cuMemcpyDtoHAsync(pixels.data(),i.staging[slot].data,pixels.size()*sizeof(DisplayPixel),
      i.presentation_stream));
  cuda_check(cuda().cuEventRecord(i.presented[slot],i.presentation_stream));
  cuda_check(cuda().cuStreamSynchronize(i.presentation_stream));
  return {width,height};
}
GpuRenderer::ImportedImage GpuRenderer::import_image(int& fd,std::size_t bytes,bool dedicated,unsigned width,
    unsigned height,unsigned array_flags) {
  impl_->current();
  CUDA_EXTERNAL_MEMORY_HANDLE_DESC description{};
  describe_external_memory(description,fd);description.size=bytes;description.flags=dedicated ? CUDA_EXTERNAL_MEMORY_DEDICATED : 0u;
  ImportedImage image;
  cuda_check(cuda().cuImportExternalMemory(&image.memory,&description));
  release_imported_handle(fd);
  try {
    CUDA_EXTERNAL_MEMORY_MIPMAPPED_ARRAY_DESC mapping{};
    mapping.arrayDesc.Width=width;mapping.arrayDesc.Height=height;mapping.arrayDesc.Depth=0;
    mapping.arrayDesc.Format=CU_AD_FORMAT_HALF;mapping.arrayDesc.NumChannels=4;
    mapping.arrayDesc.Flags=array_flags;mapping.numLevels=1;
    cuda_check(cuda().cuExternalMemoryGetMappedMipmappedArray(&image.mapped,image.memory,&mapping));
    cuda_check(cuda().cuMipmappedArrayGetLevel(&image.array,image.mapped,0));
  } catch (...) {
    if (image.mapped) cuda().cuMipmappedArrayDestroy(image.mapped);
    cuda().cuDestroyExternalMemory(image.memory);
    throw;
  }
  return image;
}
CUexternalSemaphore GpuRenderer::import_semaphore(int& fd) {
  impl_->current();
  CUDA_EXTERNAL_SEMAPHORE_HANDLE_DESC description{};
  describe_external_semaphore(description,fd);
  CUexternalSemaphore semaphore{};
  cuda_check(cuda().cuImportExternalSemaphore(&semaphore,&description));
  release_imported_handle(fd);
  return semaphore;
}
void GpuRenderer::release_image(ImportedImage& image) {
  auto& i=*impl_; i.current();
  // A copy into the image may still be queued on the presentation stream.
  cuda_check(cuda().cuStreamSynchronize(i.presentation_stream));
  if (image.mapped) cuda_check(cuda().cuMipmappedArrayDestroy(image.mapped));
  if (image.memory) cuda_check(cuda().cuDestroyExternalMemory(image.memory));
  image={};
}
void GpuRenderer::release_semaphore(CUexternalSemaphore semaphore) {
  auto& i=*impl_; i.current();
  cuda_check(cuda().cuStreamSynchronize(i.presentation_stream));
  if (semaphore) cuda_check(cuda().cuDestroyExternalSemaphore(semaphore));
}
std::array<unsigned char,16> GpuRenderer::device_uuid() const { return impl_->uuid; }
RenderResult GpuRenderer::download() const {
  const auto& i=*impl_; i.current();
  if (!i.samples) throw std::runtime_error("No completed GPU samples to download");
  RenderResult result;
  result.rendering_space=i.params.rendering_space;
  result.color.resize(std::size_t(i.params.width)*i.params.height);
  cuda_check(cuda().cuMemcpyDtoH(result.color.data(),i.film.data,result.color.size()*sizeof(Pixel)));
  result.sample_counts.resize(result.color.size());
  cuda_check(cuda().cuMemcpyDtoH(result.sample_counts.data(),i.sample_counts.data,result.sample_counts.size()*sizeof(unsigned)));
  for (std::size_t n=0;n<result.color.size();++n) {
    auto& p=result.color[n];const auto samples=float(result.sample_counts[n]);
    p.r/=samples;p.g/=samples;p.b/=samples;p.a/=samples;
  }
  if (i.params.output==PreviewOutput::catcher) {
    result.receiver.resize(result.color.size());
    cuda_check(cuda().cuMemcpyDtoH(result.receiver.data(),i.receiver.data,result.receiver.size()*sizeof(ReceiverLighting)));
    for (std::size_t n=0;n<result.receiver.size();++n)
      result.receiver[n]=average_receiver(result.receiver[n],result.sample_counts[n]);
  }
  if (i.guides.data) {
    result.guides.resize(result.color.size());
    cuda_check(cuda().cuMemcpyDtoH(result.guides.data(),i.guides.data,result.guides.size()*sizeof(DenoiserGuide)));
  }
  return result;
}
RenderResult GpuRenderer::download_denoised() const {
  const auto& i=*impl_; i.current();
  if (!i.denoised_valid) throw std::runtime_error("No denoised result for the current samples");
  RenderResult result;
  result.rendering_space=i.params.rendering_space;
  result.color.resize(std::size_t(i.params.width)*i.params.height);
  cuda_check(cuda().cuMemcpyDtoH(result.color.data(),i.denoised.data,result.color.size()*sizeof(Pixel)));
  result.sample_counts.resize(result.color.size());
  cuda_check(cuda().cuMemcpyDtoH(result.sample_counts.data(),i.sample_counts.data,result.sample_counts.size()*sizeof(unsigned)));
  if (i.params.output==PreviewOutput::catcher) {
    // The canvas terms are averaged; the receiver estimates are the filtered ones.
    result.receiver.resize(result.color.size());
    std::vector<ReceiverEstimate> filtered(result.color.size());
    cuda_check(cuda().cuMemcpyDtoH(result.receiver.data(),i.receiver.data,result.receiver.size()*sizeof(ReceiverLighting)));
    cuda_check(cuda().cuMemcpyDtoH(filtered.data(),i.denoised_receiver.data,filtered.size()*sizeof(ReceiverEstimate)));
    for (std::size_t n=0;n<result.receiver.size();++n) {
      result.receiver[n]=average_receiver(result.receiver[n],result.sample_counts[n]);
      result.receiver[n].baseline=filtered[n].baseline;result.receiver[n].with_objects=filtered[n].with_objects;
    }
  }
  return result;
}
std::vector<DisplayPixel> GpuRenderer::download_display() const {
  const auto& i=*impl_; i.current();
  if (!i.samples) throw std::runtime_error("No completed GPU display to download");
  std::vector<DisplayPixel> result(std::size_t(i.params.width)*i.params.height);
  cuda_check(cuda().cuMemcpyDtoH(result.data(),i.display.data,result.size()*sizeof(DisplayPixel)));
  return result;
}
const std::string& GpuRenderer::device_name() const { return impl_->name; }
unsigned GpuRenderer::rebuilt_meshes() const { return impl_->rebuilt_meshes; }
unsigned GpuRenderer::uploaded_textures() const { return impl_->uploaded_textures; }
std::uint64_t GpuRenderer::allocation_count() const { return buffer_allocations; }
double GpuRenderer::batch_ms() const { return impl_->elapsed; }
std::size_t GpuRenderer::allocated_bytes() const {
  const auto& i=*impl_;
  std::size_t mesh_bytes=0;
  for (const auto& [key,mesh] : i.meshes)
    mesh_bytes+=mesh->vertices.size+mesh->triangles.size+mesh->normals.size+mesh->normal_triangles.size+mesh->surface.size+mesh->acceleration.size+
        mesh->bevel_nodes.size+mesh->bevel_triangles.size+mesh->hidden_edges.size;
  for (const auto& [key,map]:i.environment_pool) {(void)key;mesh_bytes+=map->pixels.size+map->sampling.size;}
  for (const auto& texture:i.textures) mesh_bytes+=texture->pixels.size;
  for (const auto& [key,film]:i.films) {(void)key;mesh_bytes+=film.bytes();}
  for (const auto& [key,scene]:i.scenes) {(void)key;mesh_bytes+=scene.bytes();}
  for (const auto& staging:i.staging) mesh_bytes+=staging.size;
  return mesh_bytes+i.GpuFilmState::bytes()+i.GpuSceneState::bytes()+i.parameters.size+i.records.size+i.shading->allocated_bytes()+
      i.denoiser_state.size+i.denoiser_scratch.size+i.average_color.size;
}
} // namespace vecto::solid
