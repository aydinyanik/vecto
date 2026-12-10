#include "optix_state.hpp"

#include <algorithm>

namespace vecto::solid {
void GpuRenderer::Impl::park_film() {
  if (!selected_film) return;
  const auto scene_parameters=params;
  films.insert_or_assign(*selected_film,std::move(static_cast<GpuFilmState&>(*this)));
  static_cast<GpuFilmState&>(*this)={};
  copy_gpu_scene_parameters(params,scene_parameters);
  selected_film.reset();
}
void GpuRenderer::select_scene(const RenderSceneKey& key, const Scene& scene) {
  auto& i=*impl_;i.current();
  if (i.selected_scene==key && i.source.primary==scene.primary) return;
  cuda_check(cuda().cuStreamSynchronize(i.stream));
  i.park_film();
  if (i.selected_scene) {
    i.bindings=i.params;i.scenes.insert_or_assign(*i.selected_scene,std::move(static_cast<GpuSceneState&>(i)));
  }
  i.selected_scene.reset();
  static_cast<GpuSceneState&>(i)={};
  if (const auto found=i.scenes.find(key);found!=i.scenes.end()) {
    static_cast<GpuSceneState&>(i)=std::move(found->second);i.scenes.erase(found);
    copy_gpu_scene_parameters(i.params,i.bindings);
  } else i.params.traversable=0;
  update_scene(scene);i.selected_scene=key;
}
void GpuRenderer::select_film(const RenderFilmKey& key, const RayCamera& camera,
    unsigned width, unsigned height, AdaptiveSampling sampling, bool denoise) {
  auto& i=*impl_;i.current();
  if (i.selected_scene!=key.scene) throw std::invalid_argument("GPU film belongs to an unselected scene");
  if (i.selected_film==key && i.resolved_prefix==i.source.primary && i.params.sampling==sampling && i.denoise==denoise) return;
  cuda_check(cuda().cuStreamSynchronize(i.stream));
  i.park_film();
  auto found=i.films.find(key);
  if (found!=i.films.end() && found->second.denoise!=denoise) {i.films.erase(found);found=i.films.end();}
  if (found==i.films.end()) {
    resize(width,height,denoise);i.params.camera=camera;i.params.sampling=sampling;i.params.resolution_divisor=1;
  } else {
    if (found->second.capacity_width!=width || found->second.capacity_height!=height)
      throw std::invalid_argument("GPU film mapping requires a new epoch");
    const auto scene_parameters=i.params;
    static_cast<GpuFilmState&>(i)=std::move(found->second);i.films.erase(found);
    copy_gpu_scene_parameters(i.params,scene_parameters);
    i.shading->resize(width,height);
  }
  i.selected_film=key;
  if (i.source.primary && !i.replay_complete &&
      (i.resolved_prefix!=i.source.primary || i.params.sampling!=sampling)) {
    // The next sample-zero batch clears accumulation. Never resolve an incomplete
    // replay over the new prefix or keep samples accumulated against the old one.
    i.samples=0;i.pixel_samples=0;i.sampling_progress={};i.denoised_valid=false;
  }
  const bool policy_changed=i.params.sampling!=sampling;
  if (policy_changed) {
    i.params.sampling=sampling;
    i.moments.allocate(sampling.noise_threshold>0 ? std::size_t(width)*height*sizeof(AdaptiveMoments) : 0);
    i.params.moments=reinterpret_cast<AdaptiveMoments*>(i.moments.data);
  }
  if (i.source.primary && (i.resolved_prefix!=i.source.primary || policy_changed) && !i.replay.empty()) {
    cuda_check(cuda().cuMemsetD32Async(i.sample_counts.data,0,std::size_t(width)*height,i.stream));
    if (i.moments.data) cuda_check(cuda().cuMemsetD32Async(i.moments.data,0,i.moments.size/sizeof(unsigned),i.stream));
    for (const auto& block:i.replay) {block.bind(i.params);i.launch(KernelPass::replay_primary);}
    cuda_check(cuda().cuStreamSynchronize(i.stream));i.denoised_valid=false;
    // The next normal batch compacts the replayed moments on device. Do not let
    // a stale zero-active status suppress that pass; no film readback is needed.
    i.sampling_progress.active_pixels=width*height;
  }
  i.resolved_prefix=i.source.primary;
}
void GpuRenderer::release_film(const RenderFilmKey& key) {
  auto& i=*impl_;i.current();
  const auto released=key;
  cuda_check(cuda().cuStreamSynchronize(i.stream));
  if (i.selected_film==key) i.park_film();
  i.films.erase(released);
}
void GpuRenderer::release_scene(const RenderSceneKey& key) {
  auto& i=*impl_;i.current();
  if (i.selected_film && i.selected_film->scene==key) release_film(*i.selected_film);
  std::erase_if(i.films,[&](const auto& value) {return value.first.scene==key;});
  i.scenes.erase(key);
  if (i.selected_scene==key) {i.selected_scene.reset();static_cast<GpuSceneState&>(i)={};}
  const auto used_mesh=[&](const auto& mesh) {
    if (std::ranges::find(i.source.meshes,mesh)!=i.source.meshes.end()) return true;
    return std::ranges::any_of(i.scenes,[&](const auto& saved) {
      return std::ranges::find(saved.second.source.meshes,mesh)!=saved.second.source.meshes.end();
    });
  };
  std::erase_if(i.meshes,[&](const auto& value) {return !used_mesh(value.second->source);});
  std::erase_if(i.textures,[](const auto& value) {return value->source.expired();});
  std::erase_if(i.environment_pool,[](const auto& value) {return value.second.use_count()==1;});
  // GPU work has reached its selection boundary; retained staging copies own
  // their display storage independently of the retired scene.
  if (i.scenes.empty() && !i.selected_scene) {
    i.meshes.clear();i.source_instances.clear();i.instance_handles.clear();i.instance_masks.clear();
    i.acceleration.reset();i.params.traversable=0;
  }
}
unsigned GpuRenderer::samples() const {return impl_->samples;}
unsigned GpuRenderer::resolution_divisor() const {return impl_->params.resolution_divisor;}
}  // namespace vecto::solid
