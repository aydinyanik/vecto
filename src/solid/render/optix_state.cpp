#include "optix_state.hpp"
#include <optix_stubs.h>

namespace vecto::solid {
void optix_check(OptixResult result) {
  if (result!=OPTIX_SUCCESS) throw std::runtime_error(std::string("OptiX: ")+optixGetErrorName(result));
}
void GpuRenderer::Impl::current() const { cuda_check(cuda().cuCtxSetCurrent(context)); }
void GpuRenderer::Impl::launch(KernelPass pass) {
    params.pass=pass;
    shading->configure(params,unsigned(source_instances.size()));
    cuda_check(cuda().cuMemcpyHtoDAsync(parameters.data,&params,sizeof(params),stream));
    if (pass==KernelPass::trace) shading->trace(params,parameters.data,stream,pipeline,sbt);
    else shading->utility(params,parameters.data,stream);
  }
OptixImage2D GpuRenderer::Impl::image(CUdeviceptr data, unsigned stride, OptixPixelFormat format) const {
    return {data,params.width,params.height,params.width*stride,stride,format};
  }
GpuRenderer::Impl::~Impl() {
    if (!context) return;
    cuda().cuCtxSetCurrent(context);
    cuda().cuStreamSynchronize(stream);
    if (presentation_stream) cuda().cuStreamSynchronize(presentation_stream);
    shading.reset();
    for (auto& slot:staging) slot.reset();
    for (auto event:published) if (event) cuda().cuEventDestroy(event);
    for (auto event:presented) if (event) cuda().cuEventDestroy(event);
    if (presentation_stream) cuda().cuStreamDestroy(presentation_stream);
    if (denoiser) optixDenoiserDestroy(denoiser);
    if (pipeline) optixPipelineDestroy(pipeline);
    for (auto group : {raygen,miss,shadow_miss,hit}) if (group) optixProgramGroupDestroy(group);
    if (module) optixModuleDestroy(module);
    if (optix) optixDeviceContextDestroy(optix);
    if (start) cuda().cuEventDestroy(start);
    if (finished) cuda().cuEventDestroy(finished);
    if (stream) cuda().cuStreamDestroy(stream);
    // Buffers must be freed before destroying their CUDA context.
    for (auto* buffer : {&materials,&acceleration,&mesh_views,&instances,&native_instances,
                          &film,&receiver,&display,&parameters,&records,&lights,&environment_views,&texture_views,&sample_counts,&moments,
                          &guide_film,&guides,&denoiser_input,&denoised,&denoised_receiver,&denoiser_state,&denoiser_scratch,&average_color,
                          &artwork_film,&positive_residual}) {
      if (buffer->data) cuda().cuMemFree(buffer->data);
      buffer->data=0;
    }
    replay.clear();films.clear();scenes.clear();environment_pool.clear();
    static_cast<GpuSceneState&>(*this)={};
    meshes.clear();
    environments.clear();
    textures.clear();
    cuda().cuCtxDestroy(context);
  }
}  // namespace vecto::solid
