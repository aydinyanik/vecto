#include "particles_3d_surface.hpp"

#include "particles_3d_object_branch.hpp"
#include "particles_3d_object_source.hpp"
#include "particles_3d_shape_source.hpp"
#include "particles_3d_surface_grid.hpp"
#include "particles_3d_surface_rig.hpp"
#include "solid/geometry/solid_geometry.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <unordered_set>

namespace vecto::core {
namespace {

// The identity of a grid: the mesh it is baked from and its resolution.
std::uint64_t grid_digest(std::uint64_t mesh, std::uint32_t resolution) {
  ContentHasher hash;
  hash << std::string_view("surface_grid") << mesh << resolution;
  return hash.finish().low;
}

// The Solid meshes of `pieces` in the branch root's frame, one surface piece each, meshed as
// Object-mode emitters mesh them.
Particle3DSurfaceMesh solid_mesh(const std::vector<Particle3DSolidPiece>& pieces) {
  Particle3DSurfaceMesh result;
  for (std::uint32_t index = 0; index < pieces.size(); ++index) {
    const auto& piece = pieces[index];
    const auto& m = piece.local.m;
    const double scale = std::max(std::hypot(m[0], m[4], m[8]), std::hypot(m[1], m[5], m[9]));
    if (!(scale > 0) || !std::isfinite(scale)) continue;
    solid::Mesh mesh;
    try {
      mesh = particle_3d_solid_piece_mesh(piece, .25 / scale);
    } catch (const std::runtime_error&) {
      continue;
    }
    if (mesh.vertices.size() >= UINT32_MAX - result.positions.size())
      throw std::runtime_error("3D particle surface mesh is too large.");
    const auto base = std::uint32_t(result.positions.size());
    for (const auto& vertex : mesh.vertices) {
      const auto placed = piece.local.map({vertex.x, vertex.y, vertex.z});
      result.positions.push_back({placed.x, placed.y, placed.z});
    }
    for (const auto& triangle : mesh.triangles) {
      if (triangle.a >= mesh.vertices.size() || triangle.b >= mesh.vertices.size() || triangle.c >= mesh.vertices.size())
        throw std::runtime_error("3D particle surface mesh is malformed.");
      result.triangles.push_back({base + triangle.a, base + triangle.b, base + triangle.c});
      result.pieces.push_back(index);
    }
  }
  return result;
}

// Whether `id` or a node below it is a 3D particle object.
bool holds_particles(const Document& document, const Uuid& id) {
  for (std::vector<Uuid> pending{id}; !pending.empty();) {
    const auto at = pending.back();
    pending.pop_back();
    if (const auto* group = document.find_group(at); group && group->particles_3d) return true;
    if (const auto* children = document.children_of(at)) pending.insert(pending.end(), children->begin(), children->end());
  }
  return false;
}

// Whether `owner` is `object` or one of its ancestors.
bool places(const Document& document, const Uuid& object, const Uuid& owner) {
  for (auto at = std::optional{object}; at; at = document.parent_of(*at))
    if (*at == owner) return true;
  return false;
}

bool placement_property(std::string_view property) {
  return property.starts_with("transform.") || property.starts_with("spatial.");
}

} // namespace

std::string particle_3d_surface_refusal(const Document& document, const Uuid& object, std::string_view noun) {
  if (!document.contains_node(object)) return "The listed object is missing.";
  if (holds_particles(document, object))
    return std::string(noun) + " cannot list 3D particle objects; pick a Solid or a glTF model.";
  if (particle_3d_object_model(document, object) || particle_3d_solid_branch(document, object)) return {};
  if (const auto* image = document.raster.find_image(object); image && image->gltf)
    return "This glTF model is still loading; add it once it shows.";
  return std::string(noun) + " needs a Solid (a shape with a Solid tag) or a glTF model.";
}

std::shared_ptr<const Particle3DSurfaceGrid> Particle3DSurfaceSource::model_grid(const Document& document,
    const Uuid& object, double seconds, std::uint32_t resolution) const {
  const auto surface = particle_3d_model_surface(document, object, seconds);
  if (!surface) return nullptr;
  return particle_3d_surface_grid(grid_digest(surface->digest, resolution), resolution, surface->mesh);
}

std::shared_ptr<const Particle3DSurfaceGrid> Particle3DSurfaceSource::posed_grid(const Document& document,
    const Uuid& object, double start, double end, std::uint32_t resolution, std::shared_ptr<const Particle3DSurfacePose>& pose) {
  // The rig is keyed by the model and its visible nodes; a node shown or hidden by a key changes it.
  const auto rig = particle_3d_model_rig(document, object);
  if (!rig) return nullptr;
  ContentHasher hash;
  hash << std::string_view("posable_grid") << rig->digest << resolution;
  const auto digest = hash.finish().low;
  const auto grid = particle_3d_retained_surface_grid(digest, [&] {
    return particle_3d_posable_surface_grid(rig->rig(), resolution, digest);
  });
  if (!grid) return nullptr;
  pose_words_ = particle_3d_object_pose(document, object, start, end, pose_words_);
  if (!pose_words_) return nullptr;
  auto step = particle_3d_surface_pose(*grid, pose_words_->words);
  if (!step) return nullptr;
  if (!particle_3d_same_pose(step, pose_)) pose_ = std::move(step);
  pose = pose_;
  return grid;
}

std::shared_ptr<const Particle3DSurfaceGrid> Particle3DSurfaceSource::solid_grid(const Document& document,
    const Uuid& object, double frame, std::uint32_t resolution, Particle3DShapeCapture* capture,
    const Document& authored) const {
  // A hidden object still blocks (7.4): it is read from a copy in which it and the ancestors
  // that hide it are shown. The pieces point into the document they were read from.
  std::optional<Document> shown;
  if (!document.effective_visibility(object)) {
    std::vector<Uuid> hidden;
    for (auto at = std::optional{object}; at; at = document.parent_of(*at))
      if (document.visibility_of(*at) == Visibility::off) hidden.push_back(*at);
    if (!hidden.empty()) {
      shown = document;
      if (!shown->set_visibility(hidden, Visibility::on)) shown.reset();
    }
  }
  const auto pieces = particle_3d_solid_pieces(shown ? *shown : document, object, frame, capture, &authored);
  if (!pieces || pieces->empty()) return nullptr;
  ContentHasher hash;
  hash << std::string_view("solid_surface") << pieces->size();
  for (const auto& piece : *pieces) hash_particle_3d_solid_piece(hash, piece, false);
  return particle_3d_surface_grid(grid_digest(hash.finish().low, resolution), resolution,
      [&] { return solid_mesh(*pieces); });
}

std::shared_ptr<const Particle3DSurfaceGrid> Particle3DSurfaceSource::grid(const Document& document, const Uuid& object,
    double start, double end, double fps, std::uint32_t resolution, std::unique_ptr<Particle3DShapeCapture>& capture,
    std::shared_ptr<const Particle3DSurfacePose>& pose) {
  pose.reset();
  if (!scanned_) {
    scanned_ = true;
    // An object that lost its Solid tag or its model since it was listed is skipped.
    refused_ = !particle_3d_surface_refusal(document, object, {}).empty();
    if (refused_) return nullptr;
    model_ = particle_3d_object_model(document, object);
    if (model_) {
      // The model's own node objects set its node visibility; its clip and their keys pose it.
      owners_.push_back(object);
      for (const auto& group : document.groups())
        if (group.gltf_proxy && group.gltf_proxy->reference == object) owners_.push_back(group.id);
    } else {
      owners_ = particle_3d_object_branch_owners(document, object);
      // An inherited Solid tag shapes the meshes too (its depth, bevel…).
      if (const auto ancestor = particle_3d_solid_ancestor(document, object); ancestor && !document.solids.solid(object))
        owners_.push_back(*ancestor);
    }
    const std::unordered_set<Uuid> read(owners_.begin(), owners_.end());
    // Keys that only place the object leave its shape alone.
    animated_ = std::ranges::any_of(document.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
      if (!track.enabled || !read.contains(track.owner)) return false;
      return !(placement_property(track.property) && places(document, object, track.owner));
    });
    if (model_) {
      // A clip may pose the model differently at every step.
      const auto* image = document.raster.find_image(object);
      animated_ = animated_ || (image && image->gltf && image->gltf_source && image->gltf->clip >= 0 &&
          std::size_t(image->gltf->clip) < image->gltf_source->clips.size());
    } else {
      animated_ = animated_ || particle_3d_shape_time_driven(document, owners_);
    }
  }
  if (refused_) return nullptr;
  if (model_) {
    if (animated_) return posed_grid(document, object, start / fps, end / fps, resolution, pose);
  } else {
    if (!capture) capture = std::make_unique<Particle3DShapeCapture>();
    if (animated_) {
      const auto sampled = sampled_owners_at_frame(document, start, owners_);
      return solid_grid(*sampled, object, start, resolution, capture.get(), document);
    }
  }
  if (!built_ || still_resolution_ != resolution) {
    still_ = model_ ? model_grid(document, object, start / fps, resolution)
                    : solid_grid(document, object, start, resolution, capture.get(), document);
    built_ = true;
    still_resolution_ = resolution;
  }
  return still_;
}

} // namespace vecto::core
