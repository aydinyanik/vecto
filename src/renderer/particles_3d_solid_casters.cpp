#include "particles_3d_solid_casters.hpp"

#include "solid/render/solid_frame_input.hpp"
#include "solid/render/solid_resource_store.hpp"

#include <bit>
#include <exception>
#include <mutex>

namespace vecto::renderer {
namespace {

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) {
  return (hash ^ value) * 1099511628211ULL;
}

// One store for every 3D Layer body, so a solid shared by bodies or frames meshes once.
struct CasterStore final {
  std::mutex mutex;
  solid::SolidResourceStore store{std::size_t(128) << 20, solid::kSolidTolerance};
};

CasterStore& caster_store() {
  static CasterStore store;
  return store;
}

}  // namespace

std::shared_ptr<const ParticleSolidCasters> particle_solid_casters(
    std::span<const solid::SolidFrameObject> objects) {
  if (objects.empty()) return nullptr;
  auto result = std::make_shared<ParticleSolidCasters>();
  std::uint64_t geometry = 1469598103934665603ULL;
  std::uint64_t key = geometry;
  {
    auto& shared = caster_store();
    std::lock_guard lock(shared.mutex);
    for (const auto& object : objects) {
      if (!object.path && !object.gltf) continue;
      // An object that casts no shadows (ray visibility) does not shadow particles either.
      const auto& visibility = object.gltf ? object.gltf->settings.visibility : object.solid.visibility;
      if (!visibility.secondary || !visibility.shadows) continue;
      const solid::SolidResourceStore::MeshEntry* entry{};
      try {
        entry = &shared.store.mesh(object);
      } catch (const std::exception&) {
        shared.store.evict();
        continue;
      }
      if (!entry->mesh || entry->mesh->triangles.empty()) continue;
      ParticleSolidCaster caster;
      caster.mesh = entry->mesh;
      caster.grid_from_local = object.placement;
      caster.low = {entry->low.x, entry->low.y, entry->low.z};
      caster.high = {entry->high.x, entry->high.y, entry->high.z};
      caster.receive_shadows = object.gltf ? object.gltf->settings.receive_shadows : object.solid.receive_shadows;
      result->triangles += caster.mesh->triangles.size();
      geometry = mix(geometry, std::uint64_t(reinterpret_cast<std::uintptr_t>(caster.mesh.get())));
      geometry = mix(geometry, caster.mesh->triangles.size());
      key = mix(key, caster.receive_shadows ? 1 : 2);
      result->casters.push_back(std::move(caster));
    }
  }
  if (result->casters.empty()) return nullptr;
  key = mix(key, geometry);
  for (const auto& caster : result->casters)
    for (const double value : caster.grid_from_local.m) key = mix(key, std::bit_cast<std::uint64_t>(value));
  result->geometry_key = geometry | 1;
  result->key = key | 1;
  return result;
}

}  // namespace vecto::renderer
