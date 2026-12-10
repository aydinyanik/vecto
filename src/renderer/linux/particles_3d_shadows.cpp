#include "particles_3d_shadows.hpp"

#include "particles_3d_lighting.hpp"
#include "particles_3d_materials.hpp"
#include "vecto/core/shader_program.hpp"
#include "particles_3d_solid_shadows.hpp"
#include "particles_3d_vulkan.hpp"
#include "vecto/core/particles_3d_cache.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <numbers>
#include <type_traits>

namespace vecto::renderer::particles3d {
namespace {

// The shadow block (particle_lighting.glsl): origin, flags, two row sets, the surfaces section's
// offset and three spare words, then two words per population.
constexpr std::size_t kShadowBlockSurfaces = 28, kShadowBlockLooks = 32;
// The surfaces section (particle_surface_shadow.glsl): counts and scale, the catchers, the lights.
constexpr std::size_t kSurfaceCatchers = 4, kSurfaceLights = kSurfaceCatchers + kCatcherRecordWords * kMaximumCatcherRecords;
// particle_shadow_grid.glsl: each light's words.
constexpr std::size_t kShadowLight = 8, kShadowLightStride = 40;

bool casting(const core::Particle3DLook& look) noexcept {
  return look.cast_shadows && look.shadow_density > 0 && look.blend == core::Particle3DBlend::normal;
}

bool reading(const core::Particle3DLook& look) noexcept {
  return look.receive_shadows && look.light_response > 0;
}

struct Hash final {
  std::uint64_t value{14695981039346656037ULL};
  template <class T> Hash& operator<<(const T& part) {
    static_assert(std::is_trivially_copyable_v<T>);
    std::array<unsigned char, sizeof(T)> bytes{};
    std::memcpy(bytes.data(), &part, sizeof(T));
    for (const auto byte : bytes) value = (value ^ byte) * 1099511628211ULL;
    return *this;
  }
};

}  // namespace

bool particle_casts_shadows(const core::Particle3DFrame& frame) noexcept {
  return !frame.splats && frame.shadow_columns && !frame.lights.empty() && std::ranges::any_of(frame.looks, casting);
}

bool particle_reads_shadows(const core::Particle3DFrame& frame) noexcept {
  return !frame.splats && frame.shadow_columns && !frame.lights.empty() &&
         (frame.shadow_surfaces || (frame.lit && std::ranges::any_of(frame.looks, reading)));
}

bool splat_reads_particle_shadows(const core::Particle3DFrame& frame) noexcept {
  if (!frame.splats || frame.lights.empty()) return false;
  const auto& settings = frame.splats->settings;
  return settings.light_response > 0 && (settings.receive_shadows || settings.cast_shadows);
}

std::uint32_t append_particle_shadows(std::vector<std::uint32_t>& table, const core::Particle3DFrame& frame) {
  const bool casts = particle_casts_shadows(frame), reads = particle_reads_shadows(frame);
  if (!casts && !reads) return 0;
  const bool lit_reads = frame.lit && std::ranges::any_of(frame.looks, reading);
  const auto block = static_cast<std::uint32_t>(table.size());
  const auto looks = std::max<std::size_t>(1, frame.looks.size());
  table.resize(table.size() + kShadowBlockLooks + 2 * looks);
  const std::span words(table.data() + block, table.size() - block);
  const auto put = [&](std::size_t at, double value) { words[at] = std::bit_cast<std::uint32_t>(float(value)); };
  put(0, frame.origin.x);
  put(1, frame.origin.y);
  put(2, frame.origin.z);
  words[3] = (casts ? 1U : 0U) | (lit_reads ? 2U : 0U) | (frame.shadow_surfaces ? 4U : 0U);
  // Sim world (and local) state to grid space: the output transforms' rows.
  for (const auto& [at, output] : {std::pair{4U, &frame.output_from_world}, std::pair{16U, &frame.output_from_local}})
    for (std::size_t i = 0; i < 12; ++i) put(at + i, output->m[i]);
  for (std::size_t population = 0; population < looks; ++population) {
    const auto look = frame.looks.empty() ? core::Particle3DLook{} : frame.looks[population];
    put(kShadowBlockLooks + 2 * population, casting(look) ? look.shadow_density : 0.0);
    words[kShadowBlockLooks + 2 * population + 1] = reading(look) && frame.lit ? 1U : 0U;
  }
  if (frame.shadow_surfaces) {
    // The layer's Shadow Catchers and Area Lights in grid space (absolute layer coordinates), for
    // the shadow this system draws on the layer's surfaces.
    const auto section = static_cast<std::uint32_t>(table.size());
    table[block + kShadowBlockSurfaces] = section;
    table.resize(table.size() + kSurfaceLights + kAreaLightWords * kMaximumAreaLights);
    const std::span surfaces(table.data() + section, table.size() - section);
    const core::SpatialPoint layer{};
    surfaces[0] = put_area_lights(surfaces.subspan(kSurfaceLights), frame.lights, layer);
    surfaces[1] = put_shadow_catchers(surfaces.subspan(kSurfaceCatchers, kCatcherRecordWords * kMaximumCatcherRecords),
                                      frame.catchers, layer);
    surfaces[2] = std::bit_cast<std::uint32_t>(float(kLayerMetresPerUnit));
  }
  return block;
}

std::uint64_t particle_shadow_cast_key(const core::Particle3DFrame& frame) {
  Hash hash;
  hash << frame.owner.handle() << frame.history << frame.completed_ticks << frame.seconds << frame.simulation_start
       << frame.capacity << frame.oriented << frame.events << frame.shadow_columns;
  hash << frame.origin.x << frame.origin.y << frame.origin.z;
  for (const double value : frame.output_from_world.m) hash << value;
  for (const double value : frame.output_from_local.m) hash << value;
  for (const auto& look : frame.looks) {
    hash << look.size << look.opacity << look.color.alpha << look.shape << look.blend << look.size_variation
         << look.opacity_variation << look.cast_shadows << look.shadow_density;
    for (const auto& sample : look.life) hash << sample.size << sample.opacity << sample.color[3];
    // A Material's Opacity (shader-graph.md 5.8): its constant and its program's values. The
    // program's values hash covers the pool and Field placements; the structure hash its wiring.
    if (const auto& material = look.material) {
      hash << material->opacity;
      if (const auto& program = material->program) hash << program->structure_hash << program->values_hash;
    }
  }
  for (const auto& light : frame.lights) {
    for (const double value : light.world_from_local.m) hash << value;
    hash << light.width << light.height << light.spread;
  }
  if (frame.cache) hash << frame.cache->file.get() << frame.cache->frame << frame.cache->hidden;
  return hash.value;
}

std::vector<std::uint32_t> particle_shadow_header(std::span<const core::Layer3DFrameLight> lights,
                                                  std::uint32_t columns) {
  std::vector<std::uint32_t> header(kParticleShadowHeaderWords, 0U);
  std::vector<std::uint32_t> records(kAreaLightWords * kMaximumAreaLights);
  const auto count = put_area_lights(records, lights, core::SpatialPoint{});
  const auto read = [&](std::size_t at) { return double(std::bit_cast<float>(records[at])); };
  const auto put = [&](std::size_t at, double value) { header[at] = std::bit_cast<std::uint32_t>(float(value)); };
  header[0] = count;
  header[1] = columns;
  header[2] = kParticleShadowSlices;
  header[3] = kParticleShadowHeaderWords;
  for (std::uint32_t light = 0; light < count; ++light) {
    const std::size_t record = kAreaLightWords * light, at = kShadowLight + kShadowLightStride * light;
    // The apex the light's rays leave from: behind the panel by its half size over the tangent
    // of its half spread, so the frame's cone matches the light's; a narrow light is parallel
    // (as the splat grid frames it, particles_3d_splats.cpp put_shadows).
    const double cone = read(record + 17);
    const double half = cone > 0 ? std::acos(std::clamp(cone, -1.0, 1.0)) : std::numbers::pi / 2;
    const bool orthographic = half < 0.25 * std::numbers::pi / 180;
    const double back = half >= 0.499 * std::numbers::pi || orthographic
                            ? 0.0
                            : std::max(read(record + 12), read(record + 13)) / std::tan(half);
    for (std::size_t i = 0; i < 3; ++i) {
      put(at + i, read(record + i) - read(record + 3 + i) * back);
      put(at + 12 + i, read(record + 3 + i));
      put(at + 15 + i, read(record + 6 + i));
      put(at + 18 + i, read(record + 9 + i));
    }
    header[at + 3] = orthographic ? 1U : 0U;
    put(at + 11, back);
    put(at + 21, read(record + 12));
    put(at + 22, read(record + 13));
  }
  return header;
}

std::uint64_t particle_shadow_grid_words(const std::vector<std::uint32_t>& header) {
  const std::uint64_t columns = header[1];
  return kParticleShadowHeaderWords + std::uint64_t(header[0]) * columns * columns * (kParticleShadowSlices + 1);
}

std::shared_ptr<Buffer> Cache::record_particle_shadow_grid(Slot& slot, std::span<const ParticleShadowCaster> casters,
                                                           std::vector<std::uint32_t> header, double keep,
                                                           const std::vector<std::uint32_t>* splat_header,
                                                           VkDeviceSize splat_offset, VkDeviceSize splat_bytes,
                                                           const std::vector<std::uint32_t>* solid_header,
                                                           const Buffer* solid_layer, std::string& diagnostic) {
  // The particle layer, then the copied splat layer and the copied solid layer: each its header
  // and columns.
  const auto words = particle_shadow_grid_words(header);
  const VkDeviceSize header_bytes = kParticleShadowHeaderWords * sizeof(std::uint32_t);
  std::vector<std::uint32_t> splat;
  if (splat_header) {
    splat = *splat_header;
    header[4] = static_cast<std::uint32_t>(words);
    splat[3] = static_cast<std::uint32_t>(words + kParticleShadowHeaderWords);
  }
  const VkDeviceSize particle_bytes = words * sizeof(std::uint32_t);
  const VkDeviceSize solid_offset = particle_bytes + (splat_header ? header_bytes + splat_bytes : 0);
  std::vector<std::uint32_t> solid;
  VkDeviceSize solid_bytes = 0;
  if (solid_header && solid_layer) {
    solid = *solid_header;
    solid_bytes = solid_shadow_words(solid) * sizeof(std::uint32_t);
    header[5] = static_cast<std::uint32_t>(solid_offset / sizeof(std::uint32_t));
    solid[3] = header[5] + kParticleShadowHeaderWords;
  }
  const VkDeviceSize bytes = solid_offset + solid_bytes;
  auto built = std::make_shared<Buffer>();
  if (!built->allocate(gpu, bytes, false, budget_, pool_)) {
    diagnostic = "3D particle shadows need " + std::to_string(bytes) + " GPU bytes; " +
                 std::to_string(available_image_bytes()) + " budget bytes available.";
    return nullptr;
  }
  if (!slot.particle_shadow_descriptors) {
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * kMaximumParticleShadowCasters};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = kMaximumParticleShadowCasters;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    if (vkCreateDescriptorPool(gpu.device, &pool, nullptr, &slot.particle_shadow_descriptors) != VK_SUCCESS) return nullptr;
  }
  // One set per caster: its state (1), its table (2) and the grid (3).
  std::vector<VkDescriptorSet> sets;
  for (const auto& caster : casters) {
    VkDescriptorSet set{};
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = slot.particle_shadow_descriptors;
    allocation.descriptorSetCount = 1;
    allocation.pSetLayouts = &bindings;
    if (vkAllocateDescriptorSets(gpu.device, &allocation, &set) != VK_SUCCESS) return nullptr;
    const auto& state = caster.slot->state->channels;
    const auto& table = *caster.slot->forces;
    const std::array<VkDescriptorBufferInfo, 3> buffers{
        {{state.buffer, 0, state.size}, {table.buffer, 0, table.size}, {built->buffer, 0, bytes}}};
    std::array<VkWriteDescriptorSet, 3> writes{};
    for (std::uint32_t i = 0; i < writes.size(); ++i) {
      auto& write = writes[i];
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstSet = set;
      write.dstBinding = i + 1;
      write.descriptorCount = 1;
      write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      write.pBufferInfo = &buffers[i];
    }
    vkUpdateDescriptorSets(gpu.device, std::uint32_t(writes.size()), writes.data(), 0, nullptr);
    sets.push_back(set);
  }

  const auto command = slot.command;
  const auto barrier = [&](VkAccessFlags source, VkPipelineStageFlags from, VkAccessFlags destination,
                           VkPipelineStageFlags to) {
    VkMemoryBarrier memory{};
    memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    memory.srcAccessMask = source;
    memory.dstAccessMask = destination;
    vkCmdPipelineBarrier(command, from, to, 0, 1, &memory, 0, nullptr, 0, nullptr);
  };
  const auto compute = [&] {
    barrier(VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  };
  const auto dispatch = [&](VkDescriptorSet set, const SimulationPush& push, std::uint64_t threads) {
    if (!threads) return;
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(command, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push),
                       &push);
    // At most 65535 groups per dimension: split rows of 65535 groups.
    const auto groups = (threads + 255) / 256;
    vkCmdDispatch(command, static_cast<std::uint32_t>(std::min<std::uint64_t>(groups, 65535)),
                  static_cast<std::uint32_t>((groups + 65534) / 65535), 1);
  };
  const auto caster_push = [&](const ParticleShadowCaster& caster, std::uint32_t stage) {
    SimulationPush push{};
    push.emission = {float(caster.frame->seconds), float(caster.state_seconds), float(keep), 0};
    push.ids = {caster.slot->state->count, stage, caster.slot->table_ticks, 0};
    return push;
  };
  // The casters' simulations were submitted before this: their state and tables are written.
  barrier(VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT,
          VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  vkCmdFillBuffer(command, built->buffer, 0, bytes, 0);
  barrier(VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
          VK_PIPELINE_STAGE_TRANSFER_BIT);
  vkCmdUpdateBuffer(command, built->buffer, 0, header.size() * sizeof(std::uint32_t), header.data());
  if (splat_header) {
    // The splat grid prepare_splats() just recorded into the slot's `live`.
    vkCmdUpdateBuffer(command, built->buffer, particle_bytes, splat.size() * sizeof(std::uint32_t), splat.data());
    barrier(VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
    const VkBufferCopy copy{splat_offset, particle_bytes + kParticleShadowHeaderWords * sizeof(std::uint32_t), splat_bytes};
    vkCmdCopyBuffer(command, slot.live->buffer, built->buffer, 1, &copy);
  }
  if (solid_bytes) {
    // The solid layer record_solid_shadow_layer() built (in this slot or an earlier one).
    vkCmdUpdateBuffer(command, built->buffer, solid_offset, header_bytes, solid.data());
    barrier(VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
    const VkBufferCopy copy{header_bytes, solid_offset + header_bytes, solid_bytes - header_bytes};
    vkCmdCopyBuffer(command, solid_layer->buffer, built->buffer, 1, &copy);
  }
  barrier(VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  if (casters.empty()) {
    // Only the splat or solid layer: nothing to deposit.
    slot.particle_shadows = built;
    return built;
  }
  // A caster with a Material on its particles (shader-graph.md SG-005) needs the Material variant;
  // it reads the other casters' looks exactly as the plain kernel does.
  const bool materials = std::ranges::any_of(casters, [](const auto& caster) {
    return caster.slot->state && caster.slot->state->frame && particle_materials(*caster.slot->state->frame);
  });
  // A variant that failed to compile falls back to the plain kernel: the look's own opacity.
  const auto variant = materials ? particle_shadow_material_pipeline.ready() : VK_NULL_HANDLE;
  const auto kernel = variant ? variant : particle_shadow_pipeline;
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, kernel);
  for (std::size_t k = 0; k < casters.size(); ++k)
    dispatch(sets[k], caster_push(casters[k], 0), casters[k].slot->state->count);
  compute();
  auto fit = caster_push(casters.front(), 1);
  fit.slots = {header[0], 0, 0, 0};
  dispatch(sets.front(), fit, header[0]);
  compute();
  for (std::size_t k = 0; k < casters.size(); ++k)
    dispatch(sets[k], caster_push(casters[k], 2), casters[k].slot->state->count);
  compute();
  auto sums = caster_push(casters.front(), 3);
  const auto columns = std::uint64_t(header[0]) * header[1] * header[1];
  sums.slots = {static_cast<std::uint32_t>(columns), 0, 0, 0};
  dispatch(sets.front(), sums, columns);
  // Every later submission (the layer's draws) reads the finished grid.
  barrier(VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  slot.particle_shadows = built;
  return built;
}

std::shared_ptr<Buffer> Cache::kept_particle_shadows(std::uint64_t key) const {
  const auto found = std::ranges::find(particle_shadow_grids_, key, &decltype(particle_shadow_grids_)::value_type::first);
  return found == particle_shadow_grids_.end() ? nullptr : found->second;
}

void Cache::keep_particle_shadows(std::uint64_t key, std::shared_ptr<Buffer> grid) {
  // Two grids: the frame shown and the one before it (a scrub back), each up to 16 lights' columns.
  constexpr std::size_t kKept = 2;
  std::erase_if(particle_shadow_grids_, [&](const auto& kept) { return kept.first == key; });
  particle_shadow_grids_.insert(particle_shadow_grids_.begin(), {key, std::move(grid)});
  if (particle_shadow_grids_.size() > kKept) particle_shadow_grids_.resize(kKept);
}

}  // namespace vecto::renderer::particles3d
