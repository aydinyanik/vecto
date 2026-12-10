#include "solid_resource_store.hpp"
#include "solid/geometry/parametric_mesh.hpp"
#include "gltf_mesh_transport.hpp"
#include "external_artwork.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
namespace vecto::solid {
std::shared_ptr<RenderBudget::Reservation> SolidResourceStore::pin_image(const void* identity,std::size_t bytes) {
  if (const auto found=images_.find(identity);found!=images_.end())
    if (auto retained=found->second.lock()) return retained;
  std::erase_if(images_,[](const auto& entry) {return entry.second.expired();});
  auto reservation=ledger->reserve(RenderAllocation::textures,bytes);
  images_.insert_or_assign(identity,reservation);return reservation;
}
std::shared_ptr<RenderBudget::Reservation> SolidResourceStore::pin_texture(const CanvasTexture& texture) {
  if (texture.reservation && texture.reservation->budget==ledger) return texture.reservation;
  if (texture.host_reservation && texture.host_reservation->budget==ledger) return texture.host_reservation;
  return pin_image(&texture,texture.pixels.capacity()*sizeof(Pixel)+texture.source_pixels.capacity()*sizeof(SourcePixel)+(texture.external ? texture.external->bytes : 0));
}
std::shared_ptr<RenderBudget::Reservation> SolidResourceStore::pin_environment(const EnvironmentMap& map) {
  return pin_image(&map,map.pixels.capacity()*sizeof(Vec3)+map.sampling.capacity()*sizeof(EnvironmentAlias));
}
namespace {
template<class T> std::size_t vector_bytes(const std::vector<T>& values) { return values.capacity()*sizeof(T); }
std::size_t mesh_bytes(const Mesh& mesh) {
  return vector_bytes(mesh.vertices)+vector_bytes(mesh.triangles)+vector_bytes(mesh.normals)+
      vector_bytes(mesh.normal_triangles)+vector_bytes(mesh.surface)+sizeof(Mesh);
}
std::size_t basis_bytes(const SurfaceBasis& basis) {
  return vector_bytes(basis.points)+vector_bytes(basis.triangles)+vector_bytes(basis.rim)+basis.boundary.size()/8+
      vector_bytes(basis.distance)+vector_bytes(basis.puff)+vector_bytes(basis.profile_gradient)+sizeof(SurfaceBasis);
}
}
std::size_t SolidResourceStore::MeshKeyHash::operator()(const MeshKey& key) const noexcept {
  core::ContentHasher hasher;
  const auto& g=key.geometry;
  hasher<<key.path.low<<key.path.high<<g.mode<<g.direction<<g.depth<<g.bevel_radius<<g.smoothing<<g.angle_limit
        <<g.smoothing_angle<<g.inflate_amount;
  if (key.parametric_3d) {
    hasher << key.parametric_3d->kind << key.parametric_3d->edges << key.parametric_3d->variant;
    for (const auto& number : core::parametric_3d_numbers()) hasher << (*key.parametric_3d).*number.member;
  }
  return core::ContentFingerprintHash{}(hasher.finish());
}
SolidResourceStore::SolidResourceStore(std::size_t budget_bytes, double tolerance) : tolerance_(tolerance), budget_(budget_bytes),
    plane_mesh_(std::make_shared<const Mesh>(Mesh{{{-1,0,-1},{-1,0,1},{1,0,1},{1,0,-1}},{{0,1,2},{0,2,3}}})) {
  if (!(tolerance>0) || !std::isfinite(tolerance)) throw std::runtime_error("Invalid solid tolerance");
}
const SolidResourceStore::MeshEntry& SolidResourceStore::mesh(const SolidFrameObject& object) {
  const MeshKey key{object.gltf ? gltf_mesh_fingerprint(object) : core::path_fingerprint(*object.path),
      object.gltf || object.parametric_3d ? core::SolidIntent{} : solid_geometry_fields(object.solid),
      object.parametric_3d ? std::optional(*object.parametric_3d) : std::nullopt};
  if (const auto found=meshes_.find(key);found!=meshes_.end()) {
    recent_meshes_.splice(recent_meshes_.begin(),recent_meshes_,found->second.recent);
    return found->second;
  }
  // Sampled GLTF deformations are disposable. Keeping many historical CPU poses
  // can exhaust the shared CPU/GPU allowance before the next BLAS is admitted.
  // Current scenes and in-flight backends retain their mesh and reservation.
  if (object.gltf) for (auto at=recent_meshes_.begin();at!=recent_meshes_.end();) {
    const auto found=meshes_.find(*at);
    if (!found->second.gltf_pose || found->second.mesh.use_count()>1) {++at;continue;}
    bytes_-=found->second.bytes;meshes_.erase(found);at=recent_meshes_.erase(at);
  }
  const auto started=std::chrono::steady_clock::now();
  std::shared_ptr<const SurfaceBasis> basis;
  if (!object.gltf && !object.parametric_3d && uses_surface_basis(object.solid)) {
    if (const auto found=bases_.find(key.path);found!=bases_.end()) {
      recent_bases_.splice(recent_bases_.begin(),recent_bases_,found->second.recent);
      basis=found->second.basis;
    } else {
      basis=std::make_shared<const SurfaceBasis>(make_surface_basis(*object.path,tolerance_));
      const auto bytes=basis_bytes(*basis);
      auto reservation=reserve_cache(bytes);
      recent_bases_.push_front(key.path);
      try {
        bases_.emplace(key.path, BasisEntry{basis, bytes, recent_bases_.begin(),
                                         std::move(reservation)});
      } catch (...) {
        recent_bases_.pop_front();
        throw;
      }
      bytes_ += bytes;
      ++stats_.basis_builds;
    }
  }
  MeshEntry entry;
  entry.gltf_pose=object.gltf && (object.gltf->source->nodes.at(object.gltf_node).skin.has_value() ||
      !object.gltf->pose->weights.at(object.gltf_node).empty());
  entry.mesh=std::make_shared<const Mesh>(object.gltf ? make_gltf_mesh(object) :
      object.parametric_3d ? make_parametric_mesh(*object.parametric_3d) :
      make_solid_mesh(*object.path,object.solid,tolerance_,basis.get()));
  constexpr float infinity=std::numeric_limits<float>::infinity();
  entry.low={infinity,infinity,infinity};entry.high={-infinity,-infinity,-infinity};
  for (const auto p:entry.mesh->vertices) {
    entry.low={std::min(entry.low.x,p.x),std::min(entry.low.y,p.y),std::min(entry.low.z,p.z)};
    entry.high={std::max(entry.high.x,p.x),std::max(entry.high.y,p.y),std::max(entry.high.z,p.z)};
  }
  entry.bytes=mesh_bytes(*entry.mesh);
  entry.reservation=reserve_cache(entry.bytes);
  recent_meshes_.push_front(key);
  entry.recent = recent_meshes_.begin();
  const auto inserted = [&] {
    try {
      return meshes_.emplace(key, std::move(entry)).first;
    } catch (...) {
      recent_meshes_.pop_front();
      throw;
    }
  }();
  bytes_ += inserted->second.bytes;
  ++stats_.mesh_builds;
  stats_.mesh_ms += std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - started).count();
  return inserted->second;
}
std::shared_ptr<const Mesh> SolidResourceStore::offset_mesh(const std::shared_ptr<const Mesh>& base, float offset) {
  std::erase_if(offset_, [](const OffsetMesh& entry) { return entry.mesh.expired() || entry.base.expired(); });
  for (const auto& entry : offset_) {
    if (entry.base.lock() != base || entry.offset != offset) continue;
    if (auto mesh = entry.mesh.lock()) return mesh;
  }
  auto copy = std::make_shared<Mesh>(*base);
  // Per-vertex normals move each vertex; a mesh with face normals moves along each face's.
  const bool vertex_normals = copy->normals.size() == copy->vertices.size() && copy->normal_triangles.empty();
  std::vector<Vec3> directions(copy->vertices.size());
  if (vertex_normals) {
    directions = copy->normals;
  } else {
    for (const auto& triangle : copy->triangles) {
      const auto& a = base->vertices[triangle.a];
      const auto& b = base->vertices[triangle.b];
      const auto& c = base->vertices[triangle.c];
      const Vec3 ab{b.x - a.x, b.y - a.y, b.z - a.z};
      const Vec3 ac{c.x - a.x, c.y - a.y, c.z - a.z};
      const Vec3 face{ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z, ab.x * ac.y - ab.y * ac.x};
      for (const auto index : {triangle.a, triangle.b, triangle.c}) {
        directions[index].x += face.x;
        directions[index].y += face.y;
        directions[index].z += face.z;
      }
    }
  }
  for (std::size_t index = 0; index < copy->vertices.size(); ++index) {
    const auto& d = directions[index];
    const float length = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (!(length > 0) || !std::isfinite(length)) continue;
    auto& vertex = copy->vertices[index];
    vertex.x += d.x / length * offset;
    vertex.y += d.y / length * offset;
    vertex.z += d.z / length * offset;
  }
  OffsetMesh entry{base, offset, copy, reserve_cache(mesh_bytes(*copy))};
  offset_.push_back(std::move(entry));
  return copy;
}
void SolidResourceStore::evict() {
  evict_to(budget_);
}
std::shared_ptr<RenderBudget::Reservation> SolidResourceStore::reserve_cache(std::size_t bytes) {
  evict_to(bytes<budget_ ? budget_-bytes : 0);
  try {return ledger->reserve(RenderAllocation::shared,bytes);}
  catch (const RenderBudgetExceeded&) {
    evict_to(0);
    return ledger->reserve(RenderAllocation::shared,bytes);
  }
}
void SolidResourceStore::evict_to(std::size_t target) {
  // Least recently used first; meshes the current scene (or a backend) still holds stay.
  for (auto at=recent_meshes_.end();bytes_>target && at!=recent_meshes_.begin();) {
    --at;
    const auto found=meshes_.find(*at);
    if (found->second.mesh.use_count()>1) continue;
    bytes_-=found->second.bytes;meshes_.erase(found);
    at=recent_meshes_.erase(at);
  }
  for (auto at=recent_bases_.end();bytes_>target && at!=recent_bases_.begin();) {
    --at;
    const auto found=bases_.find(*at);
    if (found->second.basis.use_count()>1) continue;
    bytes_-=found->second.bytes;bases_.erase(found);at=recent_bases_.erase(at);
  }
}
}
