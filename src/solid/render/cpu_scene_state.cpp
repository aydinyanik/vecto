#include "cpu_scene_state.hpp"
#include <utility>
namespace vecto::solid {
namespace {
// Fewer instances of one mesh keep their instance geometries, which trace faster (5 to 13 %
// in a cloud of 100,000 spheres): Embree stores their inverse transforms, and derives an
// array's whenever a ray visits it. An instance geometry costs 0.8 microseconds to create,
// so a group this size rebuilds in about 3 ms either way.
constexpr std::uint32_t kInstanceArrayMinimum=4096;
// Traversal masks are three bits (kVisibilityCamera, kVisibilityPhysical, kVisibilityBaseline).
constexpr std::size_t kTraversalMasks=8;
constexpr std::uint32_t kNoArray=~0u;
}
CpuMesh::~CpuMesh() {if (scene) embree_runtime().rtcReleaseScene(scene);}
CpuSceneState::~CpuSceneState() {if (scene) embree_runtime().rtcReleaseScene(scene);}
CpuSceneState::CpuSceneState(CpuSceneState&& other) noexcept { *this=std::move(other); }
CpuSceneState& CpuSceneState::operator=(CpuSceneState&& other) noexcept {
  if (this==&other) return *this;
  if (scene) embree_runtime().rtcReleaseScene(scene);
  scene=std::exchange(other.scene,nullptr);source=std::move(other.source);
  meshes=std::move(other.meshes);mesh_views=std::move(other.mesh_views);
  traced_instances=std::move(other.traced_instances);traced_meshes=std::move(other.traced_meshes);
  traced_masks=std::move(other.traced_masks);displacement=std::move(other.displacement);
  environments=std::move(other.environments);textures=std::move(other.textures);
  opaque_shadows=other.opaque_shadows;binding_reservation=std::move(other.binding_reservation);
  primary_slots=other.primary_slots;
  // Moved, never copied: the scene shares the transforms' storage.
  instance_geometries=std::move(other.instance_geometries);
  array_instances=std::move(other.array_instances);
  array_transforms=std::move(other.array_transforms);
  return *this;
}
void CpuSceneState::attach_instances(RTCDevice device, std::span<const Instance> instances,
    std::span<const std::uint8_t> masks, std::span<const std::shared_ptr<CpuMesh>> scene_meshes) {
  auto& api=embree_runtime();
  // Instances of one mesh with one traversal mask can share an instance array.
  const auto group=[&](std::size_t instance) {
    return std::size_t(instances[instance].mesh)*kTraversalMasks+masks[instance];
  };
  std::vector<std::uint32_t> counts(scene_meshes.size()*kTraversalMasks);
  for (std::size_t n=0;n<instances.size();++n) ++counts[group(n)];
  // Where each array's instances start in array_instances; kNoArray for a small group.
  std::vector<std::uint32_t> next(counts.size(),kNoArray);
  std::uint32_t shared=0;
  for (std::size_t n=0;n<counts.size();++n) {
    if (counts[n]<kInstanceArrayMinimum) continue;
    next[n]=shared;
    shared+=counts[n];
  }
  instance_geometries.clear();
  array_instances.resize(shared);
  // One spare element: Embree may read whole vectors at the end of a shared buffer.
  array_transforms.resize(std::size_t(shared)+1);
  for (std::size_t n=0;n<instances.size();++n) {
    const auto& instance=instances[n];
    auto& slot=next[group(n)];
    if (slot!=kNoArray) {
      array_instances[slot]=std::uint32_t(n);
      array_transforms[slot]=instance.world_from_local;
      ++slot;
      continue;
    }
    const auto geometry=api.rtcNewGeometry(device,RTC_GEOMETRY_TYPE_INSTANCE);
    api.rtcSetGeometryInstancedScene(geometry,scene_meshes[instance.mesh]->scene);
    api.rtcSetGeometryTransform(geometry,0,RTC_FORMAT_FLOAT3X4_ROW_MAJOR,instance.world_from_local.values);
    api.rtcSetGeometryMask(geometry,masks[n]);
    api.rtcCommitGeometry(geometry);
    api.rtcAttachGeometryByID(scene,geometry,unsigned(instance_geometries.size()));
    api.rtcReleaseGeometry(geometry);
    instance_geometries.push_back({std::uint32_t(n),false});
  }
  for (std::size_t n=0;n<counts.size();++n) {
    if (next[n]==kNoArray) continue;
    // `next` has advanced past the group's last instance.
    const auto first=next[n]-counts[n];
    const auto geometry=api.rtcNewGeometry(device,RTC_GEOMETRY_TYPE_INSTANCE_ARRAY);
    api.rtcSetGeometryInstancedScene(geometry,scene_meshes[n/kTraversalMasks]->scene);
    api.rtcSetSharedGeometryBuffer(geometry,RTC_BUFFER_TYPE_TRANSFORM,0,RTC_FORMAT_FLOAT3X4_ROW_MAJOR,
        array_transforms.data(),first*sizeof(Transform),sizeof(Transform),counts[n]);
    api.rtcSetGeometryMask(geometry,unsigned(n%kTraversalMasks));
    api.rtcCommitGeometry(geometry);
    api.rtcAttachGeometryByID(scene,geometry,unsigned(instance_geometries.size()));
    api.rtcReleaseGeometry(geometry);
    instance_geometries.push_back({first,true});
  }
}
}
