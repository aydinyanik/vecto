#include "particles_3d_object_shapes.hpp"

#include "particles_3d_object_branch.hpp"
#include "particles_3d_fields.hpp"
#include "shader_graph_resolve.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/surface_material.hpp"
#include "particles_3d_shape_source.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/spatial.hpp"

#include <atomic>
#include <list>
#include <mutex>
#include <unordered_set>

namespace vecto::core {
namespace {

const ImageIntent* model(const Document& document, const Uuid& id) {
  const auto* image = document.raster.find_image(id);
  return image && !image->video && image->gltf && image->gltf_source ? image : nullptr;
}

// The Solid fills below `root`, in the appearance owner's frame.
// A copy's Material reads its particle (SG-006): Particle Info and the Random and Particle
// Property Fields, in artboard-local World (origin 0, as surfaces read Fields) with the system's
// physics units for velocities.
std::shared_ptr<const ResolvedSurfaceMaterial> particle_surface(const Document& document, const Uuid& owner,
    double frame, const std::shared_ptr<const ResolvedSurfaceMaterial>& surface) {
  if (!surface || surface->material.empty()) return surface;
  ShadingParticleFrame particles;
  if (const auto* board = document.owning_artboard(owner))
    if (const auto* world = document.physics.physics_world(board->id)) particles.units = world->units_per_meter;
  auto resolved = *surface;
  (void)apply_particle_surface_graph(document, owner, frame, particles, resolved);
  return std::make_shared<const ResolvedSurfaceMaterial>(std::move(resolved));
}

void append_solids(Particle3DObject& object, const Document& document, const Uuid& root,
                   const SpatialMatrix& owner_from_root, const Particle3DShapeContext& context) {
  if (!particle_3d_solid_branch(document, root)) return;
  const auto pieces = particle_3d_solid_pieces(document, root, context.frame, context.capture, context.authored);
  if (!pieces) return;
  for (const auto& piece : *pieces) {
    if (!piece.path || !piece.solid) continue;
    Particle3DObjectPiece result;
    result.owner = piece.solid->owner;
    result.placement = compose(owner_from_root, piece.local);
    result.path = piece.path;
    result.solid = *piece.solid;
    result.parametric_3d = piece.parametric;
    result.surface_material = particle_surface(document, root, context.frame, piece.surface);
    object.pieces.push_back(std::move(result));
  }
}

// The visible mesh primitives of the glTF model `image`, in the appearance owner's frame.
void append_model(Particle3DObject& object, const Document& document, const ImageIntent& image,
                  const SpatialMatrix& owner_inverse, double seconds) {
  const auto model_world = spatial_world(document, image.id);
  if (!model_world) return;
  const auto pixels = gltf_frame_sample(document, image, seconds);
  const auto frame = pixels ? std::dynamic_pointer_cast<const GltfFrame>(pixels->external) : nullptr;
  if (!frame || !frame->source || !frame->pose) return;
  const auto owner_from_model = compose(owner_inverse, *model_world);
  const auto& source = *frame->source;
  for (std::size_t node = 0; node < source.nodes.size(); ++node) {
    const auto mesh = source.nodes[node].mesh;
    const bool hidden = node < frame->node_visibility.size() && !frame->node_visibility[node];
    if (!mesh || hidden || !gltf_scene_node(*frame, node)) continue;
    const auto bounds = gltf_node_bounds(source, *frame->pose, node);
    const auto placement = compose(owner_from_model, gltf_node_placement(*frame, node));
    for (std::size_t primitive = 0; primitive < source.meshes[*mesh].primitives.size(); ++primitive) {
      Particle3DObjectPiece result;
      result.owner = image.id;
      result.placement = placement;
      result.gltf = frame;
      result.gltf_node = node;
      result.gltf_primitive = primitive;
      result.gltf_bounds = bounds;
      object.pieces.push_back(std::move(result));
    }
  }
}

// Every glTF model at or below `root`, in hierarchy order; nested particle objects are skipped.
void append_models(Particle3DObject& object, const Document& document, const Uuid& root,
                   const SpatialMatrix& owner_inverse, double seconds) {
  std::vector<Uuid> pending{root};
  std::unordered_set<Uuid> seen;
  while (!pending.empty() && seen.size() < 4096) {
    const auto id = pending.back();
    pending.pop_back();
    if (!seen.insert(id).second) continue;
    if (id != root) {
      if (const auto* group = document.find_group(id); group && group->particles_3d) continue;
      if (!document.enabled_of(id).value_or(true) || document.visibility_of(id) == Visibility::off) continue;
    }
    if (const auto* image = model(document, id)) append_model(object, document, *image, owner_inverse, seconds);
    if (const auto* children = document.children_of(id))
      for (auto child = children->rbegin(); child != children->rend(); ++child) pending.push_back(*child);
  }
}

bool same_shared(const std::shared_ptr<const CanonicalPath>& a, const std::shared_ptr<const CanonicalPath>& b) {
  if (a == b) return true;
  return a && b && path_fingerprint(*a) == path_fingerprint(*b);
}

// Everything that places and shapes the copies; the Material is compared apart (same_materials).
bool same_piece(const Particle3DObjectPiece& a, const Particle3DObjectPiece& b) {
  if (a.owner != b.owner || !(a.placement == b.placement) || !(a.solid == b.solid)) return false;
  if (!same_shared(a.path, b.path)) return false;
  if (bool(a.parametric_3d) != bool(b.parametric_3d)) return false;
  if (a.parametric_3d && !(*a.parametric_3d == *b.parametric_3d)) return false;
  if (bool(a.surface_material) != bool(b.surface_material)) return false;
  if (bool(a.gltf) != bool(b.gltf)) return false;
  if (!a.gltf) return true;
  return a.gltf_node == b.gltf_node && a.gltf_primitive == b.gltf_primitive && same_gltf_frame(*a.gltf, *b.gltf);
}

bool same_object(const Particle3DObject& a, const Particle3DObject& b) {
  if (a.source != b.source || a.pieces.size() != b.pieces.size()) return false;
  for (std::size_t i = 0; i < a.pieces.size(); ++i)
    if (!same_piece(a.pieces[i], b.pieces[i])) return false;
  return true;
}

bool same_materials(const Particle3DObject& a, const Particle3DObject& b) {
  for (std::size_t i = 0; i < a.pieces.size(); ++i) {
    const auto& x = a.pieces[i].surface_material;
    const auto& y = b.pieces[i].surface_material;
    if (x != y && !(x && y && *x == *y)) return false;
  }
  return true;
}

// The latest record of each nested object, most recently used first: an unchanged object keeps
// its record (and serial) over evaluations, so its particles' traced instances are not rebuilt.
// A Material edit (values or wiring) keeps the serial too: the copies are not exported again and
// the path tracer only rebinds the Material (particles_3d_object_exports.cpp).
constexpr std::size_t kRetainedObjects = 256;
struct ObjectStore final {
  std::mutex mutex;
  std::list<std::shared_ptr<const Particle3DObject>> objects;
};
ObjectStore& object_store() {
  static ObjectStore value;
  return value;
}

std::shared_ptr<const Particle3DObject> retained_object(Particle3DObject object) {
  static std::atomic<std::uint64_t> serial{};
  auto& store = object_store();
  std::lock_guard lock(store.mutex);
  for (auto it = store.objects.begin(); it != store.objects.end(); ++it) {
    if (!same_object(**it, object)) continue;
    if (!same_materials(**it, object)) {
      object.serial = (*it)->serial;
      *it = std::make_shared<const Particle3DObject>(std::move(object));
    }
    store.objects.splice(store.objects.begin(), store.objects, it);
    return store.objects.front();
  }
  object.serial = ++serial;
  store.objects.push_front(std::make_shared<const Particle3DObject>(std::move(object)));
  while (store.objects.size() > kRetainedObjects) store.objects.pop_back();
  return store.objects.front();
}

}  // namespace

std::vector<std::shared_ptr<const Particle3DObject>> particle_3d_object_shapes(
    const Document& document, const GroupIntent& owner, double seconds, const Particle3DShapeContext& context) {
  std::vector<std::shared_ptr<const Particle3DObject>> result;
  const auto owner_world = spatial_world(document, owner.id);
  const auto owner_inverse = owner_world ? inverse(*owner_world) : std::nullopt;
  if (!owner_inverse) return result;
  for (const auto& child : owner.children) {
    if (const auto* nested = document.find_group(child); nested && nested->particles_3d) continue;
    if (!document.enabled_of(child).value_or(true) || document.visibility_of(child) == Visibility::off) continue;
    const auto child_world = spatial_world(document, child);
    if (!child_world) continue;
    Particle3DObject object;
    object.source = child;
    append_solids(object, document, child, compose(*owner_inverse, *child_world), context);
    append_models(object, document, child, *owner_inverse, seconds);
    if (object.pieces.empty()) continue;
    result.push_back(retained_object(std::move(object)));
  }
  return result;
}

}  // namespace vecto::core
