#include "vecto/core/surface_material.hpp"
#include "../particles_3d_objects.hpp"

#include "../particles_3d_draw.hpp"
#include "../skia_render_caches.hpp"
#include "../skia_scene_draw_internal.hpp"
#include "particles_3d_objects.hpp"
#include "particles_3d_shadow_pass.hpp"
#include "solid/render/color.hpp"
#include "solid/render/solid_frame_input.hpp"
#include "vecto/color/rgb_space.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/particles_3d_object.hpp"
#include "vecto/core/spatial.hpp"

#include "include/gpu/ganesh/GrDirectContext.h"
#include "vecto/core/shader_program.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <future>
#include <optional>
#include <string>
#include <unordered_map>

namespace vecto::renderer {
namespace {

using particles3d::kObjectRecordWords;
using particles3d::ObjectReadback;

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) {
  return (hash ^ value) * 1099511628211ULL;
}
std::uint64_t mix_real(std::uint64_t hash, double value) {
  return mix(hash, std::bit_cast<std::uint64_t>(value));
}
std::uint64_t mix_matrix(std::uint64_t hash, const core::SpatialMatrix& matrix) {
  for (const double value : matrix.m) hash = mix_real(hash, value);
  return hash;
}

// What a system's instances depend on: its simulated state, where the frame places it, the
// looks the export reads and the nested objects. Never the camera, so moving the view keeps
// the instances.
// True when a copy's Material reads its particle (SG-006): the export then carries age, lifespan
// and velocity (kObjectParticleRecordWords).
bool copies_read_particles(const core::Particle3DFrame& frame) {
  for (const auto& look : frame.looks) {
    if (!core::particle_3d_object_look(look)) continue;
    for (const auto& object : look.objects) {
      if (!object) continue;
      for (const auto& piece : object->pieces) {
        const auto& material = piece.surface_material;
        if (material && material->program.program && core::shader_program_reads_particles(*material->program.program))
          return true;
      }
    }
  }
  return false;
}

std::uint64_t export_key(const core::Particle3DFrame& frame, const ParticleObjectRequest& request,
                         core::RenderingSpace space, std::uint32_t threshold) {
  std::uint64_t key = 14695981039346656037ULL;
  // A Material edit keeps the objects' serials; whether it reads the particle changes the records.
  key = mix(key, copies_read_particles(frame) ? 0x5bd1e995ULL : 0ULL);
  key = mix(key, std::uint64_t(frame.owner.handle()));
  key = mix(key, std::uint64_t(frame.history));
  key = mix(key, std::uint64_t(frame.completed_ticks));
  key = mix_real(key, frame.seconds);
  key = mix(key, std::uint64_t(frame.capacity));
  key = mix(key, std::uint64_t(frame.oriented) | std::uint64_t(frame.events) << 1 | std::uint64_t(frame.form) << 2);
  key = mix_matrix(key, frame.output_from_world);
  key = mix_matrix(key, frame.output_from_local);
  key = mix(key, std::uint64_t(threshold));
  key = mix(key, std::uint64_t(request.participant));
  key = mix(key, std::uint64_t(space));
  for (const auto& look : frame.looks) {
    key = mix(key, std::uint64_t(look.shape) | std::uint64_t(look.sprite_pick) << 8 | std::uint64_t(look.sprite_seed) << 16);
    key = mix_real(key, look.size);
    key = mix_real(key, look.intensity);
    key = mix_real(key, look.opacity);
    key = mix_real(key, look.size_variation);
    key = mix_real(key, look.opacity_variation);
    key = mix_real(key, look.hue_variation);
    const auto color = core::color_in_space(look.color, core::ColorSpace::linear_srgb);
    for (const double channel : {color.red, color.green, color.blue, color.alpha}) key = mix_real(key, channel);
    for (const auto& sample : look.life) {
      key = mix(key, std::uint64_t(std::bit_cast<std::uint32_t>(sample.size)) |
                         std::uint64_t(std::bit_cast<std::uint32_t>(sample.opacity)) << 32);
      for (const float value : sample.color) key = mix(key, std::uint64_t(std::bit_cast<std::uint32_t>(value)));
    }
    key = mix(key, std::uint64_t(look.objects.size()));
    for (const auto& object : look.objects) key = mix(key, object ? object->serial : std::uint64_t{0});
  }
  return key ? key : 1;
}

solid::SolidInstanceShape instance_shape(const core::Particle3DObject& object) {
  solid::SolidInstanceShape shape;
  shape.pieces.reserve(object.pieces.size());
  for (const auto& piece : object.pieces) {
    solid::SolidFrameObject traced;
    traced.owner = piece.owner;
    traced.instance = std::uint32_t(shape.pieces.size());
    traced.path = piece.path;
    traced.placement = piece.placement;
    traced.solid = piece.solid;
    traced.gltf = piece.gltf;
    traced.gltf_node = piece.gltf_node;
    traced.gltf_primitive = piece.gltf_primitive;
    traced.gltf_bounds = piece.gltf_bounds;
    traced.parametric_3d = piece.parametric_3d;
    traced.surface_material = piece.surface_material;
    shape.pieces.push_back(std::move(traced));
  }
  return shape;
}

// Row-major 3x4 from an affine 4x4.
std::array<double, 12> affine_rows(const core::SpatialMatrix& matrix) {
  std::array<double, 12> rows{};
  std::copy_n(matrix.m.begin(), 12, rows.begin());
  return rows;
}

// Batch revisions: a new one for each decoded export and each Material rebind.
std::uint64_t next_batch_revision() {
  static std::atomic<std::uint64_t> revisions{};
  return ++revisions;
}

// The nested objects of `frame`'s Object looks in shape order: each distinct object once, in
// look and pick order (decode_records numbers the batch's shapes this way).
std::vector<std::shared_ptr<const core::Particle3DObject>> shape_objects(const core::Particle3DFrame& frame) {
  std::vector<std::shared_ptr<const core::Particle3DObject>> result;
  for (const auto& look : frame.looks) {
    if (!core::particle_3d_object_look(look)) continue;
    for (const auto& object : look.objects)
      if (std::ranges::find(result, object) == result.end()) result.push_back(object);
  }
  return result;
}

struct Decoded final {
  std::shared_ptr<const solid::SolidInstanceBatch> batch;  // Null: no live Object particle.
  std::string diagnostic;
  std::vector<std::shared_ptr<const core::Particle3DObject>> objects;  // The batch's shapes' sources.
};

// The path tracer's instances from an export's records (object_export.comp's layout).
Decoded decode_records(const std::uint32_t* words, std::uint32_t capacity, std::uint32_t stride,
                       const core::Particle3DFrame& frame, std::uint32_t participant, core::RenderingSpace space) {
  Decoded result;
  const std::uint32_t exported = words[0];
  const std::uint32_t count = std::min(exported, capacity);
  if (exported > capacity)
    result.diagnostic = "A 3D Particle System has " + std::to_string(exported) + " Object particles; the path tracer shows " +
                        std::to_string(capacity) + ". Lower Birth Rate or Lifespan.";
  result.objects = shape_objects(frame);
  if (!count) return result;

  auto batch = std::make_shared<solid::SolidInstanceBatch>();
  batch->owner = frame.owner;
  batch->participant = participant;
  batch->placement = frame.output_from_world;
  batch->revision = next_batch_revision();

  // Each Object look's nested objects as shapes; looks sharing an object share its shape.
  std::unordered_map<const core::Particle3DObject*, std::uint32_t> shape_of;
  std::vector<std::vector<std::uint32_t>> look_shapes(frame.looks.size());
  for (std::size_t population = 0; population < frame.looks.size(); ++population) {
    const auto& look = frame.looks[population];
    if (!core::particle_3d_object_look(look)) continue;
    for (const auto& object : look.objects) {
      const auto [found, added] = shape_of.try_emplace(object.get(), std::uint32_t(batch->shapes.size()));
      if (added) batch->shapes.push_back(instance_shape(*object));
      look_shapes[population].push_back(found->second);
    }
  }

  // Local-frame particles are placed through the system's frame, world-frame ones directly.
  const auto world_inverse = core::inverse(frame.output_from_world);
  const auto local = affine_rows(world_inverse ? core::compose(*world_inverse, frame.output_from_local) : core::SpatialMatrix{});
  const auto to_rendering = color::rgb_transform(color::LinearRgbSpace::rec709, color::rendering_rgb_space(space));
  batch->instances.reserve(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    const auto* record = words + std::size_t(index + 1) * stride;
    const auto value = [&](std::size_t word) { return std::bit_cast<float>(record[word]); };
    const std::uint32_t population = record[15] >> 8;
    if (population >= look_shapes.size() || record[12] >= look_shapes[population].size()) continue;
    const float edge = value(3);
    const double x = value(4), y = value(5), z = value(6), w = value(7);
    if (!(edge > 0) || !std::isfinite(edge) || !std::isfinite(value(0) + value(1) + value(2))) continue;

    // Position x rotation x Size, in the particle's simulation frame.
    const std::array<double, 12> own{
        (1 - 2 * (y * y + z * z)) * edge, (2 * (x * y - z * w)) * edge, (2 * (x * z + y * w)) * edge, value(0),
        (2 * (x * y + z * w)) * edge, (1 - 2 * (x * x + z * z)) * edge, (2 * (y * z - x * w)) * edge, value(1),
        (2 * (x * z - y * w)) * edge, (2 * (y * z + x * w)) * edge, (1 - 2 * (x * x + y * y)) * edge, value(2)};
    solid::SolidShapeInstance instance;
    if ((record[15] & 1U) == 0) {
      for (std::size_t k = 0; k < 12; ++k) instance.placement[k] = float(own[k]);
    } else {
      for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t column = 0; column < 4; ++column) {
          double sum = column == 3 ? local[row * 4 + 3] : 0;
          for (std::size_t k = 0; k < 3; ++k) sum += local[row * 4 + k] * own[k * 4 + column];
          instance.placement[row * 4 + column] = float(sum);
        }
      }
    }
    const auto tint = solid::convert_rgb({value(8), value(9), value(10)}, to_rendering);
    instance.tint = {std::max(tint.x, 0.f), std::max(tint.y, 0.f), std::max(tint.z, 0.f)};
    instance.opacity = std::clamp(value(11), 0.f, 1.f);
    if (stride >= particles3d::kObjectParticleRecordWords) {
      // The particle for its copy's Material (SG-006): velocity in the batch frame, like placement.
      std::array<float, 3> velocity{value(16), value(17), value(18)};
      if ((record[15] & 1U) != 0) {
        for (std::size_t row = 0; row < 3; ++row) {
          double sum = 0;
          for (std::size_t k = 0; k < 3; ++k) sum += local[row * 4 + k] * value(16 + k);
          velocity[row] = float(sum);
        }
      }
      instance.particle = true;
      instance.velocity = velocity;
      instance.age = value(19);
      instance.lifetime = value(20);
      instance.low = record[13];
      instance.high = record[14];
    }
    instance.shape = look_shapes[population][record[12]];
    instance.identity = std::uint64_t(record[13]) | std::uint64_t(record[14]) << 32;
    batch->instances.push_back(instance);
  }
  if (batch->instances.empty()) return result;
  // The GPU appends records in no particular order: by identity the instances are reproducible.
  std::ranges::sort(batch->instances, {}, &solid::SolidShapeInstance::identity);
  result.batch = std::move(batch);
  return result;
}

struct System final {
  // The latest complete export and what it was exported from.
  std::uint64_t batch_key{};
  std::shared_ptr<const solid::SolidInstanceBatch> batch;
  std::vector<std::shared_ptr<const core::Particle3DObject>> batch_objects;
  std::string diagnostic;
  // The export in flight: its records on the GPU, then their decode on a worker.
  std::uint64_t pending_key{};
  std::unique_ptr<ObjectReadback> readback;
  std::shared_ptr<const core::Particle3DFrame> pending_frame;
  std::uint32_t pending_participant{~0u};
  core::RenderingSpace pending_space{core::RenderingSpace::acescg};
  const std::uint32_t* mapped{};
  std::future<Decoded> decoding;
  bool used{};  // Requested by the current call.
};

}  // namespace

struct ParticleObjectExports::Impl final {
  std::unordered_map<std::uint64_t, System> systems;  // By system owner handle.

  ~Impl() {
    // A decode still reading mapped records finishes before they are released.
    for (auto& [owner, system] : systems) {
      (void)owner;
      if (system.decoding.valid()) system.decoding.wait();
    }
  }

  static void release(System& system) {
    if (system.readback && system.mapped) vkUnmapMemory(system.readback->device, system.readback->records->memory);
    system.mapped = nullptr;
    system.readback.reset();
    system.pending_frame.reset();
    system.pending_key = 0;
  }

  // Moves a finished export into `batch`. False while the GPU or the decode still works.
  static bool collect(System& system, bool wait) {
    if (!system.readback) return true;
    if (!system.decoding.valid()) {
      const auto& readback = *system.readback;
      if (wait) {
        if (vkWaitForFences(readback.device, 1, &readback.fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) return false;
      } else if (vkGetFenceStatus(readback.device, readback.fence) != VK_SUCCESS) {
        return false;
      }
      void* data{};
      if (vkMapMemory(readback.device, readback.records->memory, 0, VK_WHOLE_SIZE, 0, &data) != VK_SUCCESS) {
        system.diagnostic = "The 3D particle export could not be read back.";
        system.batch.reset();
        system.batch_key = system.pending_key;
        release(system);
        return true;
      }
      system.mapped = static_cast<const std::uint32_t*>(data);
      system.decoding = std::async(wait ? std::launch::deferred : std::launch::async,
          [words = system.mapped, capacity = readback.capacity, stride = readback.record_words,
           frame = system.pending_frame, participant = system.pending_participant, space = system.pending_space] {
            return decode_records(words, capacity, stride, *frame, participant, space);
          });
    }
    if (!wait && system.decoding.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    auto decoded = system.decoding.get();
    system.batch = std::move(decoded.batch);
    system.batch_objects = std::move(decoded.objects);
    system.diagnostic = std::move(decoded.diagnostic);
    system.batch_key = system.pending_key;
    release(system);
    return true;
  }

  // Simulates `frame` as its draw will and records the export of its Object particles. True
  // when an export is in flight or the system has nothing to export at this frame.
  static bool start(System& system, const std::shared_ptr<const core::Particle3DFrame>& frame, std::uint64_t key,
                    const ParticleObjectRequest& request, core::RenderingSpace space, SceneDrawMetrics& metrics,
                    bool final_quality) {
    auto* context = GrAsDirectContext(detail::render_context());
    const auto gpu = context ? find_vulkan_devices(*context) : std::nullopt;
    if (!gpu || !gpu->queue) {
      system.batch.reset();
      system.diagnostic = "Object particles need the GPU particle renderer, which is not available here.";
      system.batch_key = key;
      return true;
    }
    auto& cache = detail::render_caches().get<particles3d::Cache>();

    detail::ParticleStaging staging;
    if (!detail::stage_particles_3d(frame, metrics, final_quality, staging)) {
      if (!staging.empty) return false;  // Not ready or still catching up: ask again.
      system.batch.reset();
      system.diagnostic.clear();
      system.batch_key = key;
      return true;
    }
    // The staged simulation stays a history checkpoint; its slot recycles once the queue reached
    // this signal (the system's draw simulates nothing more from it).
    const auto retire = [&] {
      auto* slot = staging.slot;
      if (vkQueueSubmit(gpu->queue, 0, nullptr, slot->fence) == VK_SUCCESS) {
        slot->pending = true;
      } else {
        (void)vkQueueWaitIdle(gpu->queue);
      }
      slot->staged = 0;
      slot->replay_held = false;
      if (!frame->cache) {
        try {
          cache.remember(slot->state);
        } catch (...) {
          // History is optional; the slot must still retire.
        }
      }
    };

    auto readback = std::make_unique<ObjectReadback>();
    readback->device = gpu->device;
    readback->capacity = std::min(staging.slot->state->count, particles3d::kMaximumObjectRecords);
    readback->record_words = copies_read_particles(*frame) ? particles3d::kObjectParticleRecordWords : kObjectRecordWords;
    const auto bytes = VkDeviceSize(readback->capacity + 1) * readback->record_words * sizeof(std::uint32_t);
    readback->records = particles3d::allocate_object_records(*gpu, bytes, detail::render_caches().render_budget(gpu->render_budget));
    VkFenceCreateInfo fence{};
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    auto* slot = readback->records ? cache.acquire() : nullptr;
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    bool recorded = false;
    if (slot && vkCreateFence(gpu->device, &fence, nullptr, &readback->fence) == VK_SUCCESS &&
        vkBeginCommandBuffer(slot->command, &begin) == VK_SUCCESS) {
      std::string diagnostic;
      recorded = cache.record_object_export(*slot, {staging.slot, staging.source, staging.state_seconds}, *readback,
                                            diagnostic);
      recorded = vkEndCommandBuffer(slot->command) == VK_SUCCESS && recorded;
      // A failed recording still submits its slot (without commands), so the slot recycles.
      VkSubmitInfo submit{};
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = recorded ? 1 : 0;
      submit.pCommandBuffers = &slot->command;
      if (vkQueueSubmit(gpu->queue, 1, &submit, slot->fence) == VK_SUCCESS) {
        slot->pending = true;
      } else {
        recorded = false;
      }
      recorded = recorded && vkQueueSubmit(gpu->queue, 0, nullptr, readback->fence) == VK_SUCCESS;
    }
    retire();
    if (!recorded) {
      // The export's fence was never submitted: nothing to wait for when it is destroyed.
      if (readback->fence) {
        vkDestroyFence(gpu->device, readback->fence, nullptr);
        readback->fence = {};
      }
      system.batch.reset();
      system.diagnostic = "The 3D particle export for the path tracer does not fit the GPU staging budget.";
      system.batch_key = key;
      return true;
    }
    system.readback = std::move(readback);
    system.pending_key = key;
    system.pending_frame = frame;
    system.pending_participant = request.participant;
    system.pending_space = space;
    return true;
  }
};

ParticleObjectExports::ParticleObjectExports() : impl_(std::make_unique<Impl>()) {}
ParticleObjectExports::~ParticleObjectExports() = default;

ParticleObjectBatches ParticleObjectExports::batches(RenderCaches& caches, GrRecordingContext* context,
    std::span<const ParticleObjectRequest> requests, core::RenderingSpace space, bool final_quality, bool wait) {
  ParticleObjectBatches result;
  auto& systems = impl_->systems;
  for (auto& [owner, system] : systems) {
    (void)owner;
    system.used = false;
  }
  if (!requests.empty()) {
    const RenderCacheScope scope(caches, context);
    SceneDrawMetrics metrics;
    std::vector<std::shared_ptr<const core::Particle3DFrame>> frames;
    for (const auto& request : requests) frames.push_back(request.frame);
    // The one-time pipeline compile runs on workers; nothing here waits for it interactively.
    const bool ready = wait || particles_3d_ready(caches, context, frames);
    const auto threshold = detail::particle_preview_threshold();
    for (const auto& request : requests) {
      if (!request.frame || !std::ranges::any_of(request.frame->looks, core::particle_3d_object_look)) continue;
      auto& system = systems[request.frame->owner.handle()];
      system.used = true;
      const auto& frame = request.frame;
      const auto key = export_key(*frame, request, space, threshold);
      bool complete = system.batch_key == key && !system.readback;
      if (!complete && ready) {
        // An export in flight finishes first, even one of an older frame: its records are read
        // once, and a batch of the previous frame is better than none meanwhile.
        const bool collected = Impl::collect(system, wait);
        if (collected && system.batch_key != key) {
          Impl::start(system, frame, key, request, space, metrics, final_quality);
          if (wait) (void)Impl::collect(system, true);
        }
        complete = system.batch_key == key && !system.readback;
      }
      if (!complete) result.pending = true;
      if (complete && system.batch) {
        // A Material edit keeps the objects' serials (same export key): rebind the shapes' Materials
        // without exporting the copies again; the path tracer sees a material-only change.
        auto objects = shape_objects(*frame);
        if (objects.size() == system.batch->shapes.size() && objects != system.batch_objects) {
          auto rebound = std::make_shared<solid::SolidInstanceBatch>(*system.batch);
          for (std::size_t shape = 0; shape < objects.size(); ++shape)
            rebound->shapes[shape] = instance_shape(*objects[shape]);
          rebound->revision = next_batch_revision();
          system.batch = std::move(rebound);
          system.batch_objects = std::move(objects);
        }
      }
      if (system.batch) result.batches.push_back(system.batch);
      if (result.diagnostic.empty()) result.diagnostic = system.diagnostic;
    }
  }
  // A system that left the layer releases its export once nothing reads its records.
  std::erase_if(systems, [](auto& entry) {
    auto& system = entry.second;
    if (system.used) return false;
    if (system.decoding.valid()) system.decoding.wait();
    Impl::release(system);
    return true;
  });
  return result;
}

}  // namespace vecto::renderer
