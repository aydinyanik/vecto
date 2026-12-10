// Solids casting onto 3D particles (particles-3d.md 8.6, P3D-006 C): the 3D Layer's solid shadow
// layer, rasterized from the layer's solids and glTF meshes into one nearest depth per
// light-space column (solid_shadow.comp) and read by lit particles beside the particle layer.
#include "particles_3d_solid_shadows.hpp"

#include "particles_3d_shadows.hpp"
#include "particles_3d_vulkan.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace vecto::renderer::particles3d {
namespace {

// particle_shadow_grid.glsl: each light's words; solid_shadow.comp: each instance's words.
constexpr std::size_t kShadowLight = 8, kShadowLightStride = 40;
constexpr std::size_t kInstanceWords = 16;
// The two layers kept: the frame shown and the one before it; the meshes of the layer's and its
// regions' caster sets.
constexpr std::size_t kKeptSolidLayers = 2, kKeptSolidGeometries = 4;

float word(const std::vector<std::uint32_t>& words, std::size_t at) {
  return std::bit_cast<float>(words[at]);
}

std::array<double, 3> word3(const std::vector<std::uint32_t>& words, std::size_t at) {
  return {word(words, at), word(words, at + 1), word(words, at + 2)};
}

double dot(const std::array<double, 3>& a, const std::array<double, 3>& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// Where each distinct mesh's vertices and triangles start in the geometry words, in caster order.
struct GeometryLayout final {
  std::vector<std::uint32_t> vertex_word, triangle_word;  // Per caster.
  std::vector<const solid::Mesh*> meshes;                 // Distinct, in first-use order.
  std::uint64_t words{};
};

GeometryLayout geometry_layout(const ParticleSolidCasters& casters) {
  GeometryLayout layout;
  std::unordered_map<const solid::Mesh*, std::pair<std::uint32_t, std::uint32_t>> placed;
  for (const auto& caster : casters.casters) {
    auto [found, added] = placed.try_emplace(caster.mesh.get());
    if (added) {
      found->second.first = std::uint32_t(layout.words);
      layout.words += 3 * std::uint64_t(caster.mesh->vertices.size());
      found->second.second = std::uint32_t(layout.words);
      layout.words += 3 * std::uint64_t(caster.mesh->triangles.size());
      layout.meshes.push_back(caster.mesh.get());
    }
    layout.vertex_word.push_back(found->second.first);
    layout.triangle_word.push_back(found->second.second);
  }
  return layout;
}

// solid_raster.glsl's instances: each caster's placement and where its mesh and triangles sit.
std::vector<std::uint32_t> instance_words(const ParticleSolidCasters& casters, const GeometryLayout& placed) {
  std::vector<std::uint32_t> instances(casters.casters.size() * kInstanceWords);
  std::uint64_t first = 0;
  for (std::size_t i = 0; i < casters.casters.size(); ++i) {
    const auto& caster = casters.casters[i];
    auto* at = instances.data() + i * kInstanceWords;
    for (std::size_t k = 0; k < 12; ++k) at[k] = std::bit_cast<std::uint32_t>(float(caster.grid_from_local.m[k]));
    at[12] = placed.vertex_word[i];
    at[13] = placed.triangle_word[i];
    at[14] = std::uint32_t(first);
    at[15] = std::uint32_t(caster.mesh->triangles.size()) | (caster.receive_shadows ? 0U : 0x80000000U);
    first += caster.mesh->triangles.size();
  }
  return instances;
}

void memory_barrier(VkCommandBuffer command, VkAccessFlags source, VkPipelineStageFlags from,
                    VkAccessFlags destination, VkPipelineStageFlags to) {
  VkMemoryBarrier memory{};
  memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  memory.srcAccessMask = source;
  memory.dstAccessMask = destination;
  vkCmdPipelineBarrier(command, from, to, 0, 1, &memory, 0, nullptr, 0, nullptr);
}

// One workgroup per triangle, in rows of at most 65535.
void dispatch_triangles(VkCommandBuffer command, std::uint64_t triangles) {
  vkCmdDispatch(command, std::uint32_t(std::min<std::uint64_t>(triangles, 65535)),
                std::uint32_t((triangles + 65534) / 65535), 1);
}

}  // namespace

std::vector<std::uint32_t> solid_shadow_header(const ParticleSolidCasters& casters,
                                               std::span<const core::Layer3DFrameLight> lights,
                                               std::uint32_t columns) {
  auto header = particle_shadow_header(lights, columns);
  header[2] = 0;  // One word per column: no slices.
  const auto put = [&](std::size_t at, double value) { header[at] = std::bit_cast<std::uint32_t>(float(value)); };
  // As particle_shadow.comp fits the particle layer: at most 75 degrees off a perspective axis.
  constexpr double kWidest = 3.7320508075688772, kNear = 1e-3;
  for (std::uint32_t light = 0; light < header[0]; ++light) {
    const std::size_t frame = kShadowLight + kShadowLightStride * light;
    const auto apex = word3(header, frame), axis = word3(header, frame + 12);
    const auto u = word3(header, frame + 15), v = word3(header, frame + 18);
    const bool orthographic = header[frame + 3] != 0;
    double x0 = std::numeric_limits<double>::infinity(), y0 = x0, x1 = -x0, y1 = -x0;
    bool widest = false, any = false;
    for (const auto& caster : casters.casters) {
      // The mesh's local box: its eight corners in light space.
      std::array<std::array<double, 3>, 8> corners{};
      for (std::size_t k = 0; k < 8; ++k) {
        const core::SpatialPoint local{(k & 1) ? caster.high[0] : caster.low[0], (k & 2) ? caster.high[1] : caster.low[1],
                                       (k & 4) ? caster.high[2] : caster.low[2]};
        const auto grid = caster.grid_from_local.map(local);
        const std::array<double, 3> d{grid.x - apex[0], grid.y - apex[1], grid.z - apex[2]};
        corners[k] = {dot(d, u), dot(d, v), dot(d, axis)};
      }
      if (!orthographic && std::ranges::all_of(corners, [&](const auto& c) { return !(c[2] > kNear); }))
        continue;  // Wholly behind the apex: it shadows nothing in front of the light.
      any = true;
      for (const auto& c : corners) {
        if (!orthographic && !(c[2] > kNear)) {
          widest = true;
          continue;
        }
        const double x = orthographic ? c[0] : c[0] / c[2], y = orthographic ? c[1] : c[1] / c[2];
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
      }
    }
    if (!any) continue;  // Word 10 stays 0: nothing blocks this light.
    if (!orthographic) {
      if (widest) {
        x0 = y0 = -kWidest;
        x1 = y1 = kWidest;
      }
      x0 = std::max(x0, -kWidest);
      y0 = std::max(y0, -kWidest);
      x1 = std::min(x1, kWidest);
      y1 = std::min(y1, kWidest);
    }
    // Two percent on every side, and one spare column each side so bilinear reads stay inside.
    const double gx = std::max(.02 * (x1 - x0), 1e-6), gy = std::max(.02 * (y1 - y0), 1e-6);
    x0 -= gx;
    x1 += gx;
    y0 -= gy;
    y1 += gy;
    if (!(x1 > x0) || !(y1 > y0)) continue;
    const double sx = (columns - 2.0) / (x1 - x0), sy = (columns - 2.0) / (y1 - y0);
    put(frame + 4, x0 - 1 / sx);
    put(frame + 5, y0 - 1 / sy);
    put(frame + 6, sx);
    put(frame + 7, sy);
    put(frame + 8, 0.0);  // A cell's z is its depth along the emission axis.
    put(frame + 9, 1.0);
    header[frame + 10] = 1;
  }
  return header;
}

std::uint64_t solid_shadow_words(const std::vector<std::uint32_t>& header) {
  return kParticleShadowHeaderWords + std::uint64_t(header[0]) * header[1] * header[1];
}

std::shared_ptr<Buffer> Cache::solid_geometry(Slot& slot, const std::shared_ptr<const ParticleSolidCasters>& casters,
                                              std::string& diagnostic) {
  const auto kept = std::ranges::find(solid_geometries_, casters->geometry_key, &SolidGeometry::key);
  if (kept != solid_geometries_.end()) {
    std::rotate(solid_geometries_.begin(), kept, kept + 1);
    slot.solid_shadow_inputs.push_back(solid_geometries_.front().buffer);
    return solid_geometries_.front().buffer;
  }
  // The meshes, uploaded once per geometry (moving a solid only rewrites the instances).
  const auto placed = geometry_layout(*casters);
  if (placed.words > std::numeric_limits<std::uint32_t>::max() || casters->triangles > 65535ULL * 65535ULL) {
    diagnostic = "3D particle solids have too many triangles.";
    return nullptr;
  }
  std::vector<std::uint32_t> words;
  words.reserve(std::size_t(placed.words));
  for (const auto* mesh : placed.meshes) {
    for (const auto& p : mesh->vertices)
      for (const float value : {p.x, p.y, p.z}) words.push_back(std::bit_cast<std::uint32_t>(value));
    for (const auto& t : mesh->triangles)
      for (const auto index : {t.a, t.b, t.c}) words.push_back(std::uint32_t(index));
  }
  const VkDeviceSize bytes = words.size() * sizeof(std::uint32_t);
  auto staging = std::make_shared<Buffer>();
  auto geometry = std::make_shared<Buffer>();
  if (!staging->allocate(gpu, bytes, true, budget_, pool_) || !staging->write(words.data(), std::size_t(bytes)) ||
      !geometry->allocate(gpu, bytes, false, budget_, pool_)) {
    diagnostic = "3D particle solids need " + std::to_string(bytes) + " GPU bytes for their meshes.";
    return nullptr;
  }
  const VkBufferCopy copy{0, 0, bytes};
  vkCmdCopyBuffer(slot.command, staging->buffer, geometry->buffer, 1, &copy);
  slot.solid_shadow_inputs.push_back(std::move(staging));
  slot.solid_shadow_inputs.push_back(geometry);
  solid_geometries_.insert(solid_geometries_.begin(), {casters->geometry_key, geometry, casters});
  if (solid_geometries_.size() > kKeptSolidGeometries) solid_geometries_.resize(kKeptSolidGeometries);
  return geometry;
}

VkDescriptorSet Cache::solid_descriptors(Slot& slot, const Buffer& geometry, const Buffer& instances,
                                         const Buffer& output, VkDeviceSize output_bytes) {
  if (!slot.solid_shadow_descriptors) {
    // A slot builds the layer's solid shadow layer, a region's surface depth, or both.
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = 2;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    if (vkCreateDescriptorPool(gpu.device, &pool, nullptr, &slot.solid_shadow_descriptors) != VK_SUCCESS) return {};
  }
  VkDescriptorSet set{};
  VkDescriptorSetAllocateInfo allocation{};
  allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocation.descriptorPool = slot.solid_shadow_descriptors;
  allocation.descriptorSetCount = 1;
  allocation.pSetLayouts = &bindings;
  if (vkAllocateDescriptorSets(gpu.device, &allocation, &set) != VK_SUCCESS) return {};
  const std::array<VkDescriptorBufferInfo, 3> buffers{{{geometry.buffer, 0, geometry.size},
                                                        {instances.buffer, 0, instances.size},
                                                        {output.buffer, 0, output_bytes}}};
  std::array<VkWriteDescriptorSet, 3> writes{};
  for (std::uint32_t i = 0; i < writes.size(); ++i) {
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet = set;
    writes[i].dstBinding = i + 1;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[i].pBufferInfo = &buffers[i];
  }
  vkUpdateDescriptorSets(gpu.device, std::uint32_t(writes.size()), writes.data(), 0, nullptr);
  return set;
}

std::shared_ptr<Buffer> Cache::record_solid_shadow_layer(Slot& slot,
                                                         const std::shared_ptr<const ParticleSolidCasters>& casters,
                                                         std::span<const core::Layer3DFrameLight> lights,
                                                         std::uint32_t columns, std::vector<std::uint32_t>& header,
                                                         std::string& diagnostic) {
  if (!casters || casters->casters.empty() || lights.empty()) return nullptr;
  // The layer's identity: the casters as placed, the lights and Shadow Quality.
  std::uint64_t key = casters->key;
  const auto mix = [&](std::uint64_t value) { key = (key ^ value) * 1099511628211ULL; };
  mix(columns);
  for (const auto& light : lights) {
    for (const double value : light.world_from_local.m) mix(std::bit_cast<std::uint64_t>(value));
    mix(std::bit_cast<std::uint64_t>(light.width));
    mix(std::bit_cast<std::uint64_t>(light.height));
    mix(std::bit_cast<std::uint64_t>(light.spread));
  }
  const auto kept = std::ranges::find(solid_shadow_layers_, key, &SolidShadowLayer::key);
  if (kept != solid_shadow_layers_.end()) {
    header = kept->header;
    slot.solid_shadow_inputs.push_back(kept->buffer);
    return kept->buffer;
  }
  header = solid_shadow_header(*casters, lights, columns);
  const auto geometry = solid_geometry(slot, casters, diagnostic);
  if (!geometry) return nullptr;
  const auto instances = instance_words(*casters, geometry_layout(*casters));
  auto instance_buffer = std::make_shared<Buffer>();
  const VkDeviceSize instance_bytes = instances.size() * sizeof(std::uint32_t);
  const VkDeviceSize layer_bytes = solid_shadow_words(header) * sizeof(std::uint32_t);
  auto layer = std::make_shared<Buffer>();
  if (!instance_buffer->allocate(gpu, instance_bytes, true, budget_, pool_) ||
      !instance_buffer->write(instances.data(), std::size_t(instance_bytes)) ||
      !layer->allocate(gpu, layer_bytes, false, budget_, pool_)) {
    diagnostic = "3D particle solid shadows need " + std::to_string(layer_bytes) + " GPU bytes.";
    return nullptr;
  }
  const auto set = solid_descriptors(slot, *geometry, *instance_buffer, *layer, layer_bytes);
  if (!set) return nullptr;

  // Columns start at +infinity; the header carries the host-fitted frames.
  const auto command = slot.command;
  const VkDeviceSize header_bytes = kParticleShadowHeaderWords * sizeof(std::uint32_t);
  vkCmdFillBuffer(command, layer->buffer, header_bytes, layer_bytes - header_bytes, 0x7f800000U);
  vkCmdUpdateBuffer(command, layer->buffer, 0, header_bytes, header.data());
  memory_barrier(command, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                 VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, solid_shadow_pipeline);
  vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
  SimulationPush push{};
  push.ids = {std::uint32_t(casters->triangles), 0, std::uint32_t(casters->casters.size()), 0};
  vkCmdPushConstants(command, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
  dispatch_triangles(command, casters->triangles);
  // The layer is copied into each frame's grid (record_particle_shadow_grid).
  memory_barrier(command, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                 VK_PIPELINE_STAGE_TRANSFER_BIT);
  slot.solid_shadow_inputs.push_back(instance_buffer);
  slot.solid_shadow_inputs.push_back(layer);
  solid_shadow_layers_.insert(solid_shadow_layers_.begin(), {key, layer, header});
  if (solid_shadow_layers_.size() > kKeptSolidLayers) solid_shadow_layers_.resize(kKeptSolidLayers);
  return layer;
}

bool Cache::record_solid_depth(Slot& slot, const std::shared_ptr<const ParticleSolidCasters>& casters,
                               const core::CameraView& camera, std::uint32_t width, std::uint32_t height,
                               VkImage target, VkImageLayout layout_before, std::string& diagnostic) {
  if (!casters || casters->casters.empty() || !width || !height) return false;
  const auto geometry = solid_geometry(slot, casters, diagnostic);
  if (!geometry) return false;
  const auto instances = instance_words(*casters, geometry_layout(*casters));
  const std::uint64_t pixels = std::uint64_t(width) * height;
  const VkDeviceSize instance_bytes = instances.size() * sizeof(std::uint32_t);
  const VkDeviceSize output_bytes = pixels * 3 * sizeof(std::uint32_t);
  auto instance_buffer = std::make_shared<Buffer>();
  auto output = std::make_shared<Buffer>();
  if (!instance_buffer->allocate(gpu, instance_bytes, true, budget_, pool_) ||
      !instance_buffer->write(instances.data(), std::size_t(instance_bytes)) ||
      !output->allocate(gpu, output_bytes, false, budget_, pool_)) {
    diagnostic = "3D particle surface depth needs " + std::to_string(output_bytes) + " GPU bytes.";
    return false;
  }
  const auto set = solid_descriptors(slot, *geometry, *instance_buffer, *output, output_bytes);
  if (!set) return false;
  const auto command = slot.command;
  // +infinity as solid_depth.comp orders float bits: no surface.
  vkCmdFillBuffer(command, output->buffer, 0, pixels * sizeof(std::uint32_t), 0xff800000U);
  memory_barrier(command, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                 VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, solid_depth_pipeline);
  vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
  const auto lens = core::camera_intrinsics(camera);
  SimulationPush push{};
  for (std::size_t row = 0; row < 3; ++row) {
    auto& target_row = row == 0 ? push.x : row == 1 ? push.y : push.z;
    for (std::size_t k = 0; k < 4; ++k) target_row[k] = float(camera.world_to_view.m[4 * row + k]);
  }
  push.emission = {float(lens.fx), float(lens.fy), float(lens.cx), float(lens.cy)};
  // Clipped at the camera's near plane, as the path tracer clips (or just in front of the eye).
  const float near = camera.clip_depth ? float(std::max(camera.near_depth(), 1e-3)) : 1e-3f;
  push.ids = {std::uint32_t(casters->triangles), 0, std::uint32_t(casters->casters.size()), lens.orthographic ? 1U : 0U};
  push.slots = {width, height, std::bit_cast<std::uint32_t>(near), 0};
  const auto pushed = [&] {
    vkCmdPushConstants(command, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push),
                       &push);
  };
  pushed();
  dispatch_triangles(command, casters->triangles);
  memory_barrier(command, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                 VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  push.ids[1] = 1;
  pushed();
  const auto groups = (pixels + 63) / 64;
  vkCmdDispatch(command, std::uint32_t(std::min<std::uint64_t>(groups, 65535)), std::uint32_t((groups + 65534) / 65535), 1);
  memory_barrier(command, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                 VK_PIPELINE_STAGE_TRANSFER_BIT);
  // The packed halves into the particle image's surface depth, then readable by the tiles stage.
  VkImageMemoryBarrier image{};
  image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  image.oldLayout = layout_before;
  image.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  image.image = target;
  image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  image.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
  image.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                       nullptr, 1, &image);
  VkBufferImageCopy copy{};
  copy.bufferOffset = pixels * sizeof(std::uint32_t);
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = {width, height, 1};
  vkCmdCopyBufferToImage(command, output->buffer, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
  image.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  image.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  image.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  image.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0,
                       nullptr, 1, &image);
  slot.solid_shadow_inputs.push_back(instance_buffer);
  slot.solid_shadow_inputs.push_back(output);
  return true;
}

}  // namespace vecto::renderer::particles3d
