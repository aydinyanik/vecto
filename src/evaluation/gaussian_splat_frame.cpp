// The per-frame payload of a Gaussian Splat image (gaussian-splats.md 5): the decoded
// capture, its sampled settings, the artboard camera and the object-to-world placement.
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/gltf_time_map.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "particles_3d_fields.hpp"

#include <algorithm>
#include <optional>
#include <unordered_set>
#include <vector>

namespace vecto::core {
namespace {

// Object space to world. A glTF reference's splat object (section 11, GS-002) sits under
// the proxy of a node using its mesh: the node's glTF pose, sampled at the reference's
// source time, lies between the proxy and the object's own transform, as for the
// reference's meshes (gltf_node_placement).
std::optional<SpatialMatrix> splat_world(const Document& document, const Uuid& owner, const ImageIntent& image,
                                         double seconds) {
  if (image.splat->gltf_mesh < 0) return spatial_world(document, owner);
  const auto parent = document.parent_of(owner);
  const auto* proxy = parent ? document.find_group(*parent) : nullptr;
  if (!proxy || !proxy->gltf_proxy) return std::nullopt;
  const auto* reference = document.raster.find_image(proxy->gltf_proxy->reference);
  if (!reference || !reference->gltf || !reference->gltf_source || reference->digest != proxy->gltf_proxy->revision) {
    return std::nullopt;
  }
  const auto& source = *reference->gltf_source;
  const auto node = proxy->gltf_proxy->node;
  if (node >= source.nodes.size() || source.nodes[node].mesh != static_cast<std::size_t>(image.splat->gltf_mesh)) {
    return std::nullopt;
  }
  const auto& settings = *reference->gltf;
  if (static_cast<std::size_t>(settings.scene) >= source.scenes.size()) return std::nullopt;
  const auto& roots = source.scenes[static_cast<std::size_t>(settings.scene)].roots;
  bool in_scene = false;
  for (auto current = std::optional{node}; current && !in_scene; current = source.nodes[*current].parent) {
    in_scene = std::ranges::find(roots, *current) != roots.end();
  }
  if (!in_scene) return std::nullopt;
  const auto clip = settings.clip < 0 || static_cast<std::size_t>(settings.clip) >= source.clips.size()
      ? std::nullopt : std::optional<std::size_t>(settings.clip);
  const auto pose = sample_gltf_pose(source, clip, gltf_source_time(document, *reference, seconds));
  const auto proxy_world = spatial_world(document, proxy->id);
  if (!proxy_world) return std::nullopt;
  const auto node_world = compose(gltf_source_to_spatial(), SpatialMatrix{pose.world.at(node)});
  return compose(compose(*proxy_world, node_world), spatial_matrix(image.transform));
}

// The capture's sampled payload: its source, settings and Field programs (section 8, GS-003),
// read per splat centre in layer space by field.comp, relative to `origin` like particle
// positions.
std::shared_ptr<GaussianSplatFrame> splat_payload(const Document& document, const Uuid& owner, const ImageIntent& image,
                                                  SpatialPoint origin, double frame) {
  auto splats = std::make_shared<GaussianSplatFrame>();
  splats->source = image.splat_source;
  splats->settings = *image.splat;
  if (!image.splat->fields.empty()) {
    Particle3DFieldCompiler compiler(document, owner);
    Particle3DCoordinateFrame step;
    for (std::size_t target = 0; target < kGaussianSplatFieldTargets.size(); ++target) {
      const auto index = compiler.compile(owner, kGaussianSplatFieldTargets[target], origin, frame, step);
      if (index) splats->fields[target] = step.fields.programs()[index - 1];
    }
  }
  return splats;
}

// The casters of the capture's 3D Layer shadow grid (section 7, GS-007), in document order:
// this capture's own payload when it casts, the others sampled the same way at this frame.
std::vector<GaussianSplatCaster> splat_casters(const Document& document, const Particle3DFrame& result,
                                               double frame, double seconds) {
  std::vector<GaussianSplatCaster> casters;
  for (const auto& id : layer_3d_splat_casters(document, result.owner)) {
    if (id == result.owner) {
      casters.push_back({id, result.splats, result.output_from_local, result.origin});
      continue;
    }
    const auto* image = document.raster.find_image(id);
    if (!image || !image->splat || !image->splat_source) continue;
    const auto placement = splat_world(document, id, *image, seconds);
    if (!placement) continue;
    const auto origin = placement->map({});
    casters.push_back({id, splat_payload(document, id, *image, origin, frame), *placement, origin});
  }
  return casters;
}

}  // namespace

std::optional<SpatialMatrix> gaussian_splat_world(const Document& document, const Uuid& owner, double seconds) {
  const auto* image = document.raster.find_image(owner);
  if (!image || !image->splat) return std::nullopt;
  return splat_world(document, owner, *image, seconds);
}

std::shared_ptr<const Particle3DFrame> gaussian_splat_frame(const Document& document, const Uuid& owner,
                                                            double frame) {
  const auto* image = document.raster.find_image(owner);
  if (!image || !image->splat || !image->splat_source) return {};
  const auto* board = document.owning_artboard(owner);
  if (!board) return {};
  const auto camera = output_camera_view(document, *board);
  if (!camera) return {};
  const double fps = document.timeline(board->id).fps;
  const auto placement = splat_world(document, owner, *image, frame / fps);
  if (!placement) return {};

  auto result = std::make_shared<Particle3DFrame>();
  result->owner = owner;
  result->artboard = board->id;
  result->camera = *camera;
  result->board_to_world = affine_from(board->transform);
  result->seconds = frame / fps;
  // Object space maps straight to world: centres are never stored relative to an
  // origin, so the origin is only the placement's translation (camera-relative depth).
  result->origin = placement->map({});
  SpatialMatrix world_origin{};
  world_origin.m[3] = result->origin.x;
  world_origin.m[7] = result->origin.y;
  world_origin.m[11] = result->origin.z;
  result->output_from_world = world_origin;
  result->output_from_local = *placement;

  // Motion blur (5.2): the artboard shutter, centred on the frame. The camera chain and the
  // capture's own transform chain sample at shutter open and close; the project stage
  // widens each splat by its screen motion. Without animated chains nothing moves.
  const double shutter_angle = document.timeline(board->id).shutter_angle;
  if (shutter_angle > 0) {
    std::unordered_set<Uuid> chains;
    if (board->output_camera)
      for (auto id = std::optional{*board->output_camera}; id; id = document.parent_of(*id)) chains.insert(*id);
    for (auto id = std::optional{owner}; id; id = document.parent_of(*id)) chains.insert(*id);
    std::vector<const AnimationTrack*> tracks;
    for (const auto& track : document.composed_read_animation_tracks())
      if (track.enabled && chains.contains(track.owner)) tracks.push_back(&track);
    // A glTF reference's animation moves its splat objects as well; its pose depends only
    // on time, so the document is copied only for animation tracks.
    const bool posed = image->splat->gltf_mesh >= 0;
    if (!tracks.empty() || posed) {
      result->shutter = shutter_angle / 360 / fps;
      std::optional<Document> sampled;
      if (!tracks.empty()) sampled.emplace(document);
      std::vector<AnimationSample> samples;
      std::vector<Uuid> changed;
      for (std::size_t side = 0; side < 2; ++side) {
        const double at = frame + (side ? 0.5 : -0.5) * shutter_angle / 360;
        if (sampled) {
          samples.clear();
          changed.clear();
          for (const auto* track : tracks) {
            if (const auto value = sample_track(*track, at)) {
              samples.push_back({track->id, track->owner, track->property, *value});
              changed.push_back(track->owner);
            }
          }
          apply_animation_samples(*sampled, samples, document.mutation_revision(), changed);
        }
        const Document& view = sampled ? *sampled : document;
        result->shutter_cameras[side] = output_camera_view(view, *board).value_or(*camera);
        const auto* sampled_image = view.raster.find_image(owner);
        const auto world = sampled_image && sampled_image->splat ? splat_world(view, owner, *sampled_image, at / fps)
                                                                 : std::nullopt;
        result->shutter_output_from_local[side] = world.value_or(*placement);
        result->shutter_output_from_world[side] = world_origin;
      }
    }
  }

  auto splats = splat_payload(document, owner, *image, result->origin, frame);
  // Relighting (section 6): the 3D Layer's lights, only while the capture is lit, so Light
  // Response 0% neither gathers nor hashes them.
  if (image->splat->light_response > 0) {
    result->lights = layer_3d_frame_lights(document, owner);
    result->environment = layer_3d_frame_environment(document, owner);
  }
  // Shadows (section 7): the catchers a casting capture darkens.
  if (!result->lights.empty() && image->splat->cast_shadows) result->catchers = layer_3d_frame_catchers(document, owner);
  result->splats = std::move(splats);
  // One shadow grid per 3D Layer (GS-007): what every lit capture of the layer casts into it.
  if (!result->lights.empty()) result->splat_casters = splat_casters(document, *result, frame, frame / fps);
  // The layer's Shadow Quality sizes the grid (particles-3d.md 8.6, D20).
  if (!result->lights.empty()) result->shadow_columns = layer_3d_frame_shadow_columns(document, owner);
  return result;
}

}  // namespace vecto::core
