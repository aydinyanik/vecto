#include "offline_render.hpp"
#include "environment_cache.hpp"
#include "render.hpp"
#include "solid_scene_cache.hpp"
#include "primary_composition.hpp"
#include <algorithm>
#include <stdexcept>
#include <unordered_map>

namespace vecto::solid {
namespace {
void cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Render cancelled");
}
}
struct OfflineRenderer::Impl {
  SolidSceneCache scenes;
  EnvironmentCache environments;
  std::unique_ptr<GpuRenderer> gpu;
  std::unique_ptr<CpuRenderer> cpu;
  std::string gpu_failure; // Sticky: the CPU backend serves the rest of the job.
  std::unordered_map<LayerRenderKey,RenderSceneKey,LayerRenderKeyHash> resident;
  bool gpu_current{}, cpu_current{}; // The backend holds scenes.scene().
};
OfflineRenderer::OfflineRenderer() : impl_(std::make_unique<Impl>()) {}
OfflineRenderer::~OfflineRenderer() = default;
std::shared_ptr<RenderBudget> OfflineRenderer::budget() const {return impl_->scenes.budget();}
OfflineFrame OfflineRenderer::render(SolidFrameInput input, const OfflineOptions& options, std::stop_token stop) {
  auto& i=*impl_;
  bind_frame_identity(input);
  cancelled(stop);
  if (input.identity) {
    const auto key=input.identity->film.scene;
    if (const auto previous=i.resident.find(key.layer);previous!=i.resident.end() && previous->second!=key) {
      if (i.gpu) i.gpu->release_scene(previous->second);
      if (i.cpu) i.cpu->release_scene(previous->second);
    }
    i.resident.insert_or_assign(key.layer,key);
  }
  if (!input.width || !input.height) throw std::runtime_error("Invalid path tracer film dimensions");
  if (input.objects.empty() && input.catchers.empty() && !input.primary_region && !has_batch_instances(input))
    throw std::runtime_error("No 3D objects or shadow catchers to trace");
  OfflineFrame frame;
  frame.identity=input.identity;
  frame.width=input.width; frame.height=input.height;
  frame.reservation=i.scenes.budget()->reserve(RenderAllocation::staging,std::size_t(input.width)*input.height*sizeof(DisplayPixel));
  // The canvas worker's steps: decode the environment in the rendering space, mesh
  // what changed, then frame the camera.
  i.environments.resolve(input,stop);
  frame.environment_error=i.environments.error();
  cancelled(stop);
  if (i.scenes.update(input).any()) i.gpu_current=i.cpu_current=false;
  auto final_scene=i.scenes.scene();final_scene.retain_primary_transport=false;
  const auto camera=i.scenes.ray_camera(input.camera,input.film);
  const unsigned target=std::max(1u,options.sample_limit ? std::min(*options.sample_limit,input.settings.sample_ceiling)
                                                         : input.settings.sample_ceiling);
  const auto report=[&](unsigned samples) { if (options.progress) options.progress(samples,target); };
  if (options.device!=PreviewDevice::cpu && i.gpu_failure.empty()) {
    try {
      if (!i.gpu) i.gpu=std::make_unique<GpuRenderer>(final_scene,input.width,input.height);
      else if (!i.gpu_current && !input.identity) i.gpu->update_scene(final_scene);
      i.gpu_current=true;
      if (input.identity) {
        i.gpu->select_scene(input.identity->film.scene,final_scene);
        i.gpu->release_film(input.identity->film);
        i.gpu->select_film(input.identity->film,camera,input.width,input.height,input.settings.sampling,input.settings.denoise);
      } else i.gpu->resize(input.width,input.height,input.settings.denoise);
      // Final output dices displaced meshes for this frame's camera at the output size (SG-007).
      (void)i.gpu->refresh_displacement(camera,true);
      // Sample 0 restarts accumulation and adaptivity at full resolution.
      for (unsigned sample=0;sample<target;++sample) {
        cancelled(stop);
        i.gpu->batch(camera,sample,1,input.settings.sampling);
        frame.samples=sample+1; report(frame.samples);
        if (!i.gpu->sampling_progress().active_pixels) break; // Every pixel converged.
      }
      cancelled(stop);
      if (input.settings.denoise) { (void)i.gpu->denoise(); frame.denoised=true; }
      frame.pixels=i.gpu->download_display();
      frame.backend="NVIDIA / OptiX, "+i.gpu->device_name();
      return frame;
    } catch (const std::exception& error) {
      cancelled(stop);
      if (options.device==PreviewDevice::nvidia) throw;
      i.gpu_failure=error.what(); i.gpu.reset(); i.gpu_current=false;
      frame.samples=0; frame.denoised=false;
    }
  }
  frame.fallback=i.gpu_failure;
  if (!i.cpu) i.cpu=std::make_unique<CpuRenderer>(final_scene);
  else if (!i.cpu_current && !input.identity) i.cpu->update_scene(final_scene);
  i.cpu_current=true;
  if (input.identity) {
    i.cpu->select_scene(input.identity->film.scene,final_scene);
    i.cpu->release_film(input.identity->film);
    i.cpu->select_film(input.identity->film,camera,input.width,input.height,1,input.settings.sampling,input.settings.denoise);
  } else i.cpu->reset(camera,input.width,input.height,1,input.settings.sampling,input.settings.denoise);
  // Final output dices displaced meshes for this frame's camera before its first sample (SG-007).
  (void)i.cpu->refresh_displacement(true);
  while (i.cpu->samples()<target) {
    cancelled(stop);
    if (!i.cpu->batch(50)) continue; // The slice ended inside a sample.
    frame.samples=i.cpu->samples(); report(frame.samples);
    if (!i.cpu->sampling_progress().active_pixels) break;
  }
  cancelled(stop);
  if (input.settings.denoise) {
    if (!i.cpu->denoise([&](double) { return !stop.stop_requested(); })) {
      cancelled(stop);
      throw std::runtime_error("CPU denoising did not complete");
    }
    frame.denoised=true;
  }
  const auto display=i.cpu->display();
  frame.pixels.assign(display.begin(),display.end());
  frame.backend="CPU / Embree";
  return frame;
}
}
