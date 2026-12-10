#include "vecto/platform/environment.hpp"
#include "gpu_scene_state.hpp"
#include "optix_state.hpp"
#include "scene_validation.hpp"
#include "primary_composition.hpp"
#include "color.hpp"
#include "artwork_raster.hpp"
#include "wireframe_edges.hpp"
#include "solid/geometry/mesh_wire_edges.hpp"
#include <optix_stubs.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
namespace vecto::solid {
std::size_t GpuSceneState::bytes() const noexcept {
  return materials.size+acceleration.size+mesh_views.size+instances.size+native_instances.size+
      lights.size+environment_views.size+texture_views.size+shader_words.size+shader_pool.size+shader_maps.size+
      particles.size;
}
namespace {
OptixTraversableHandle build_acceleration(OptixDeviceContext context, CUstream stream,
    const OptixBuildInput& input, Buffer& storage,const std::shared_ptr<RenderBudget>& budget,
    std::shared_ptr<RenderBudget::Reservation>& retained,RenderAllocation kind) {
  OptixAccelBuildOptions build{};
  build.buildFlags=OPTIX_BUILD_FLAG_PREFER_FAST_TRACE;
  build.operation=OPTIX_BUILD_OPERATION_BUILD;
  OptixAccelBufferSizes sizes{};
  optix_check(optixAccelComputeMemoryUsage(context,&build,&input,1,&sizes));
  auto temporary=budget->reserve(RenderAllocation::staging,sizes.tempSizeInBytes);
  auto reservation=retained;
  if (!reservation || reservation->bytes<sizes.outputSizeInBytes)
    reservation=budget->reserve(kind,sizes.outputSizeInBytes);
  Buffer scratch;
  scratch.allocate(sizes.tempSizeInBytes);
  storage.allocate(sizes.outputSizeInBytes);
  OptixTraversableHandle handle{};
  optix_check(optixAccelBuild(context,stream,&build,&input,1,scratch.data,scratch.size,
                            storage.data,storage.size,&handle,nullptr,0));
  cuda_check(cuda().cuStreamSynchronize(stream)); // construction only; scratch may now be released
  retained=std::move(reservation);
  return handle;
}
}
void GpuRenderer::Impl::bind_instances(const Scene& scene,bool force) {
  // Diced meshes (gpu_displacement.cpp) follow the scene's meshes; their instances point to them.
  auto views=displacement.base_views;
  auto traced=scene.instances;
  std::vector<OptixTraversableHandle> handles;
  handles.reserve(scene.instances.size());
  for (const auto& instance:scene.instances) handles.push_back(displacement.base_handles[instance.mesh]);
  for (const auto& diced:displacement.meshes) {
    if (!diced->diced) continue;
    const auto index=std::uint32_t(views.size());
    MeshView view{reinterpret_cast<const Vec3*>(diced->positions.data),reinterpret_cast<const Triangle*>(diced->triangles.data),
        reinterpret_cast<const Vec3*>(diced->normals.data)};
    view.diced=reinterpret_cast<const DicedMeshView*>(diced->view.data);
    views.push_back(view);
    for (const auto instance:diced->group.instances) {
      traced[instance].mesh=index;
      handles[instance]=diced->handle;
    }
  }
  std::vector<OptixInstance> native;
  native.reserve(scene.instances.size());
  std::vector<unsigned> masks;
  masks.reserve(scene.instances.size());
  for (unsigned index=0;index<scene.instances.size();++index) {
    const auto& entry=scene.instances[index];
    OptixInstance instance{};
    std::copy_n(entry.world_from_local.values,12,instance.transform);
    instance.instanceId=index; instance.visibilityMask=traversal_mask(entry,scene.materials[entry.material]);
    instance.traversableHandle=handles[index];
    native.push_back(instance);
    masks.push_back(instance.visibilityMask);
  }
  mesh_views.allocate(views.size()*sizeof(MeshView),views.data());
  instances.allocate(traced.size()*sizeof(Instance),traced.data());
  native_instances.allocate(native.size()*sizeof(OptixInstance),native.data());
  OptixBuildInput input{}; input.type=OPTIX_BUILD_INPUT_TYPE_INSTANCES;
  input.instanceArray.instances=native_instances.data;
  input.instanceArray.numInstances=unsigned(native.size());
  // Transform-only edits rebuild only this instance structure; material-only edits
  // just replace the buffers above. A rebuilt or refitted mesh structure moves the
  // instances' bounds, so `force` rebuilds it too.
  if (force || source_instances!=scene.instances || instance_handles!=handles || instance_masks!=masks)
    params.traversable=build_acceleration(optix,stream,input,acceleration,budget,acceleration_reservation,
        RenderAllocation::scenes);
  source_instances=scene.instances;instance_handles=std::move(handles);instance_masks=std::move(masks);
  params.meshes=reinterpret_cast<MeshView*>(mesh_views.data);
  params.instances=reinterpret_cast<Instance*>(instances.data);
}
void GpuRenderer::update_scene(const Scene& scene) {
  validate_scene(scene);
  auto& i=*impl_; i.current();
  const auto update_started=std::chrono::steady_clock::now();
  if (scene.budget) i.budget=scene.budget;
  const auto binding_bytes=scene.meshes.size()*sizeof(MeshView)+scene.instances.size()*(sizeof(Instance)+sizeof(OptixInstance))+
      scene.materials.size()*sizeof(Material)+std::max(std::size_t(1),scene.lights.size())*sizeof(AreaLight)+
      std::max(std::size_t(1),scene.environments.size())*sizeof(EnvironmentView)+scene.textures.size()*sizeof(TextureView);
  if (!i.binding_reservation || i.binding_reservation->bytes<binding_bytes)
    i.binding_reservation=i.budget->reserve(RenderAllocation::scenes,binding_bytes);
  i.denoised_valid=false; i.samples=0; i.rebuilt_meshes=0;
  i.uploaded_textures=0;
  // Textures first: displacement reads them through the Material programs.
  // Cache by immutable artwork identity, not material/plane/camera revisions.
  std::erase_if(i.textures,[](const auto& entry) {return entry->source.expired();});
  std::vector<TextureView> textures;
  for (const auto& source:scene.textures) {
    auto found=std::ranges::find_if(i.textures,[&](const auto& entry) {return entry->source.matches(source);});
    if (found==i.textures.end()) {
      auto entry=std::make_unique<DeviceTexture>();entry->source=TextureConversionIdentity(source);
      if (vecto::platform::environment_set("VECTO_SOLID_LATENCY_TRACE"))
        std::fprintf(stderr,"solid-texture-upload width=%u height=%u source_map=%d\n",source->width,source->height,int(!source->source_pixels.empty()));
      const auto texels=source->pixels.empty() ? artwork_chain_texels(source->width,source->height) : source->pixels.size();
      entry->reservation=i.budget->reserve(RenderAllocation::textures,source->source_pixels.empty() ? texels*sizeof(Pixel) : source->source_pixels.size()*sizeof(SourcePixel));
      if (!source->source_pixels.empty()) entry->pixels.allocate(source->source_pixels.size()*sizeof(SourcePixel),source->source_pixels.data());
      else if (!source->pixels.empty()) entry->pixels.allocate(source->pixels.size()*sizeof(Pixel),source->pixels.data());
      else {
        // An incomplete source/prefix cannot produce an adoptable body.
        if (!source->external) throw std::runtime_error("Artwork has no pixels");
        convert_external_artwork(*i.shading,*source->external,scene.rendering_space,i.stream,entry->pixels,source->artwork_mode);
      }
      i.textures.push_back(std::move(entry));found=i.textures.end()-1;++i.uploaded_textures;
    }
    textures.push_back({source->source_pixels.empty() ? reinterpret_cast<Pixel*>((*found)->pixels.data) : nullptr,source->width,source->height,
        source->source_pixels.empty() ? nullptr : reinterpret_cast<SourcePixel*>((*found)->pixels.data)});
  }
  if (!textures.empty()) i.texture_views.allocate(textures.size()*sizeof(TextureView),textures.data());
  else i.texture_views.reset();
  i.params.textures=reinterpret_cast<TextureView*>(i.texture_views.data);
  // The worker admits a scene only after the preceding batch/presentation ended.
  // Device meshes follow the shared mesh, not its index: reordering never rebuilds.
  std::vector<MeshView> views;
  std::vector<OptixTraversableHandle> mesh_handles;
  const auto bevelled=bevel_meshes(scene);
  const auto wired=wireframe_meshes(scene);
  for (const auto& source:scene.meshes) {
    auto found=i.meshes.find(source.get());
    if (found==i.meshes.end()) {
      const auto& data=*source;
      auto mesh=std::make_unique<DeviceMesh>();
      mesh->source=source;
      mesh->geometry_reservation=i.budget->reserve(RenderAllocation::shared,
          (data.vertices.size()+data.normals.size())*sizeof(Vec3)+
          (data.triangles.size()+data.normal_triangles.size())*sizeof(Triangle)+data.surface.size()*sizeof(SurfaceVertex));
      mesh->vertices.allocate(data.vertices.size()*sizeof(Vec3),data.vertices.data());
      mesh->triangles.allocate(data.triangles.size()*sizeof(Triangle),data.triangles.data());
      if (!data.normals.empty()) mesh->normals.allocate(data.normals.size()*sizeof(Vec3),data.normals.data());
      if (!data.normal_triangles.empty())
        mesh->normal_triangles.allocate(data.normal_triangles.size()*sizeof(Triangle),data.normal_triangles.data());
      if (!data.surface.empty()) mesh->surface.allocate(data.surface.size()*sizeof(SurfaceVertex),data.surface.data());
      const unsigned flags=OPTIX_GEOMETRY_FLAG_NONE;
      OptixBuildInput input{};
      input.type=OPTIX_BUILD_INPUT_TYPE_TRIANGLES;
      auto& triangles=input.triangleArray;
      triangles.vertexBuffers=&mesh->vertices.data; triangles.numVertices=unsigned(data.vertices.size());
      triangles.vertexFormat=OPTIX_VERTEX_FORMAT_FLOAT3; triangles.vertexStrideInBytes=sizeof(Vec3);
      triangles.indexBuffer=mesh->triangles.data; triangles.numIndexTriplets=unsigned(data.triangles.size());
      triangles.indexFormat=OPTIX_INDICES_FORMAT_UNSIGNED_INT3; triangles.indexStrideInBytes=sizeof(Triangle);
      triangles.flags=&flags; triangles.numSbtRecords=1;
      mesh->handle=build_acceleration(i.optix,i.stream,input,mesh->acceleration,i.budget,
          mesh->acceleration_reservation,RenderAllocation::shared);
      found=i.meshes.emplace(source.get(),std::move(mesh)).first;++i.rebuilt_meshes;
    }
    const auto& slot=found->second;
    if (bevelled[views.size()] && !slot->bevel_nodes.data) {
      // Bevel probe hierarchy (bevel_bvh.hpp): built on the host once, then kept with the mesh.
      if (const auto bvh=build_bevel_bvh(*source)) {
        slot->bevel_nodes.allocate(bvh->nodes.size()*sizeof(BevelNode),bvh->nodes.data());
        slot->bevel_triangles.allocate(bvh->triangles.size()*sizeof(std::uint32_t),bvh->triangles.data());
        slot->bevel_nodes.account(i.budget,RenderAllocation::shared);
        slot->bevel_triangles.account(i.budget,RenderAllocation::shared);
      }
    }
    MeshView view{reinterpret_cast<Vec3*>(slot->vertices.data),reinterpret_cast<Triangle*>(slot->triangles.data),
                  reinterpret_cast<Vec3*>(slot->normals.data),reinterpret_cast<Triangle*>(slot->normal_triangles.data),
                  reinterpret_cast<SurfaceVertex*>(slot->surface.data)};
    view.bevel_nodes=reinterpret_cast<const BevelNode*>(slot->bevel_nodes.data);
    view.bevel_triangles=reinterpret_cast<const std::uint32_t*>(slot->bevel_triangles.data);
    if (wired[views.size()] && !slot->hidden_edges.data) {
      // Wireframe hidden edges (wireframe_edges.hpp): derived on the host once, kept with the mesh.
      const auto edges=wire_hidden_edges(*source);
      if (!edges.empty()) {
        slot->hidden_edges.allocate(edges.size()*sizeof(std::uint8_t),edges.data());
        slot->hidden_edges.account(i.budget,RenderAllocation::shared);
      }
    }
    view.hidden_edges=reinterpret_cast<const std::uint8_t*>(slot->hidden_edges.data);
    views.push_back(view);
    mesh_handles.push_back(slot->handle);
  }
  i.displacement.base_views=std::move(views);
  i.displacement.base_handles=std::move(mesh_handles);
  i.materials.allocate(scene.materials.size()*sizeof(Material),scene.materials.data());
  // Material graph programs; one element keeps the pointers valid when no Material has one.
  static const std::uint32_t no_word{};
  static const float no_value{};
  i.shader_words.allocate(std::max(std::size_t(1),scene.shader_words.size())*sizeof(std::uint32_t),
                          scene.shader_words.empty() ? &no_word : scene.shader_words.data());
  i.shader_pool.allocate(std::max(std::size_t(1),scene.shader_pool.size())*sizeof(float),
                         scene.shader_pool.empty() ? &no_value : scene.shader_pool.data());
  static const SurfaceMap no_map{};
  i.shader_maps.allocate(std::max(std::size_t(1),scene.shader_maps.size())*sizeof(SurfaceMap),
                         scene.shader_maps.empty() ? &no_map : scene.shader_maps.data());
  static const core::shader::field::FieldParticle no_particle{};
  i.particles.allocate(std::max(std::size_t(1),scene.particles.size())*sizeof(core::shader::field::FieldParticle),
                       scene.particles.empty() ? &no_particle : scene.particles.data());
  i.lights.allocate(std::max(std::size_t(1),scene.lights.size())*sizeof(AreaLight),
                    scene.lights.empty() ? nullptr : scene.lights.data());
  i.params.materials=reinterpret_cast<Material*>(i.materials.data);
  i.params.shader_words=reinterpret_cast<const std::uint32_t*>(i.shader_words.data);
  i.params.shader_pool=reinterpret_cast<const float*>(i.shader_pool.data);
  i.params.shader_maps=reinterpret_cast<const SurfaceMap*>(i.shader_maps.data);
  i.params.particles=reinterpret_cast<const core::shader::field::FieldParticle*>(i.particles.data);
  // Displacement (SG-007): match the diced meshes and redisplace value edits on the device
  // buffers above, then bind the instances with diced meshes in place of their base meshes.
  i.source=scene;
  const bool refitted=i.update_displacement(scene);
  i.bind_instances(scene,i.rebuilt_meshes>0 || refitted);
  i.primary_slots=primary_record_slots(scene.instances);
  std::erase_if(i.meshes,[&](const auto& value) {
    return std::ranges::find(scene.meshes,value.second->source)==scene.meshes.end() &&
        std::ranges::none_of(i.scenes,[&](const auto& entry) {
          return std::ranges::find(entry.second.source.meshes,value.second->source)!=entry.second.source.meshes.end();
        });
  });
  i.params.lights=reinterpret_cast<AreaLight*>(i.lights.data); i.params.light_count=unsigned(scene.lights.size());
  i.params.opaque_shadows=opaque_shadow_scene(scene);
  i.params.bounces=scene.bounces;
  i.params.environment_low=scene.environment_low; i.params.environment_high=scene.environment_high;
  i.environments.resize(scene.environments.size());
  std::vector<EnvironmentView> environments;
  for (std::size_t n=0;n<scene.environments.size();++n) {
    const auto& source=scene.environments[n];
    auto view=environment_view(source);
    auto& slot=i.environments[n];
    if (!source.map) slot.reset();
    else {
      if (!slot || slot->source!=source.map) {
        auto cached=i.environment_pool.find(source.map.get());
        if (cached==i.environment_pool.end()) {
          auto prepared=std::make_shared<DeviceEnvironment>();prepared->source=source.map;
          prepared->reservation=i.budget->reserve(RenderAllocation::textures,
              source.map->pixels.size()*sizeof(Vec3)+source.map->sampling.size()*sizeof(EnvironmentAlias));
          prepared->pixels.allocate(source.map->pixels.size()*sizeof(Vec3),source.map->pixels.data());
          prepared->sampling.allocate(source.map->sampling.size()*sizeof(EnvironmentAlias),source.map->sampling.data());
          cached=i.environment_pool.emplace(source.map.get(),std::move(prepared)).first;
        }
        slot=cached->second;
      }
      view.pixels=reinterpret_cast<Vec3*>(slot->pixels.data);
      view.sampling=reinterpret_cast<EnvironmentAlias*>(slot->sampling.data);
    }
    environments.push_back(view);
  }
  i.environment_views.allocate(std::max(std::size_t(1),environments.size())*sizeof(EnvironmentView),
      environments.empty() ? nullptr : environments.data());
  i.params.environments=reinterpret_cast<EnvironmentView*>(i.environment_views.data);
  i.params.environment_count=unsigned(environments.size());
  i.params.primary=bool(scene.primary);i.params.primary_prefix=~0u;i.params.receiver_backdrop=~0u;
  if (scene.primary) {
    i.params.primary_region=unsigned(scene.primary->id.ordinal);i.params.prefix_revision=scene.primary->prefix_revision;
    i.params.blend_space=scene.primary->program->blend_space;
    if (scene.primary->receiver_backdrop) {
      const auto found=std::ranges::find(scene.textures,scene.primary->receiver_backdrop);
      if (found==scene.textures.end()) throw std::runtime_error("GPU receiver backdrop texture is missing");
      i.params.receiver_backdrop=unsigned(found-scene.textures.begin());
    }
    if (scene.primary->prefix) {
      const auto found=std::ranges::find(scene.textures,scene.primary->prefix);
      if (found==scene.textures.end()) throw std::runtime_error("GPU primary prefix texture is missing");
      i.params.primary_prefix=unsigned(found-scene.textures.begin());
    }
  }
  std::erase_if(i.textures,[](const auto& entry) {return entry->source.expired();});
  std::erase_if(i.environment_pool,[](const auto& value) {return value.second.use_count()==1;});
  i.params.rendering_space=scene.rendering_space; i.params.to_rec709=rendering_to_rec709(scene.rendering_space);
  i.params.from_rec709=color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(scene.rendering_space));
  if (vecto::platform::environment_set("VECTO_SOLID_LATENCY_TRACE")) {
    // Includes the kernels queued above: the trace waits for them, the renderer does not.
    cuda_check(cuda().cuStreamSynchronize(i.stream),"scene update trace");
    const std::chrono::duration<double,std::milli> elapsed=std::chrono::steady_clock::now()-update_started;
    std::fprintf(stderr,"solid-scene-update ms=%.2f rebuilt_meshes=%u uploaded_textures=%u diced_meshes=%zu\n",
        elapsed.count(),i.rebuilt_meshes,i.uploaded_textures,i.displacement.meshes.size());
  }
}
}
