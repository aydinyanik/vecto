// File > Export 3D Layer (alembic.md 14): continues a System on the baker's GPU context and reads
// back every live particle as its look draws it (object_export.comp in its every-look mode) and the
// recorded Trail points (trails.comp's history rows), mapped into the System's output space.
#include "particles_3d_bake_impl.hpp"
#include "particles_3d_objects.hpp"
#include "particles_3d_state.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/spatial.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace vecto::renderer {
namespace {
void check(bool ok, const std::string& message) {
  if (!ok) throw std::runtime_error(message);
}

// The rotation of a matrix's linear part (its columns normalised), as a quaternion x, y, z, w.
std::array<double, 4> rotation_of(const core::SpatialMatrix& matrix) {
  const auto& m = matrix.m;
  double r[3][3]{};
  for (int column = 0; column < 3; ++column) {
    const double x = m[column], y = m[4 + column], z = m[8 + column];
    const double length = std::sqrt(x * x + y * y + z * z);
    const double scale = length > 0 ? 1 / length : 0;
    r[0][column] = x * scale;
    r[1][column] = y * scale;
    r[2][column] = z * scale;
  }
  const double trace = r[0][0] + r[1][1] + r[2][2];
  std::array<double, 4> q{};
  if (trace > 0) {
    const double s = std::sqrt(trace + 1) * 2;
    q = {(r[2][1] - r[1][2]) / s, (r[0][2] - r[2][0]) / s, (r[1][0] - r[0][1]) / s, s / 4};
  } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
    const double s = std::sqrt(1 + r[0][0] - r[1][1] - r[2][2]) * 2;
    q = {s / 4, (r[0][1] + r[1][0]) / s, (r[0][2] + r[2][0]) / s, (r[2][1] - r[1][2]) / s};
  } else if (r[1][1] > r[2][2]) {
    const double s = std::sqrt(1 + r[1][1] - r[0][0] - r[2][2]) * 2;
    q = {(r[0][1] + r[1][0]) / s, s / 4, (r[1][2] + r[2][1]) / s, (r[0][2] - r[2][0]) / s};
  } else {
    const double s = std::sqrt(1 + r[2][2] - r[0][0] - r[1][1]) * 2;
    q = {(r[0][2] + r[2][0]) / s, (r[1][2] + r[2][1]) / s, s / 4, (r[1][0] - r[0][1]) / s};
  }
  return q;
}

std::array<float, 4> multiply(const std::array<double, 4>& a, const std::array<float, 4>& b) {
  return {float(a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1]),
          float(a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0]),
          float(a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3]),
          float(a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2])};
}

// Output space from one of the System's frames: its matrix, rotation and uniform scale.
struct Placement final {
  core::SpatialMatrix matrix;
  std::array<double, 4> rotation{};
  double scale{1};

  explicit Placement(const core::SpatialMatrix& value) : matrix(value), rotation(rotation_of(value)) {
    const auto& m = value.m;
    const double determinant = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) +
                               m[2] * (m[4] * m[9] - m[5] * m[8]);
    scale = std::cbrt(std::abs(determinant));
  }
  [[nodiscard]] std::array<float, 3> point(double x, double y, double z) const noexcept {
    const auto p = matrix.map({x, y, z});
    return {float(p.x), float(p.y), float(p.z)};
  }
  [[nodiscard]] std::array<float, 3> vector(double x, double y, double z) const noexcept {
    const auto& m = matrix.m;
    return {float(m[0] * x + m[1] * y + m[2] * z), float(m[4] * x + m[5] * y + m[6] * z),
            float(m[8] * x + m[9] * y + m[10] * z)};
  }
};

constexpr std::uint32_t kStateRows = 11;  // Position, velocity, birth, life, ID low/high, flags.
}  // namespace

Particle3DExportRecord Particle3DBaker::export_frame(const std::shared_ptr<const core::Particle3DFrame>& evaluated) {
  auto& self = *impl_;
  const auto& particles = *evaluated;
  const auto& gpu = *self.gpu;
  auto& cache = *self.cache;
  Particle3DExportRecord result;
  if (particles.runs.empty()) return result;  // Nothing born yet.
  if (particles.splat_births) check(cache.splat_records_staged(particles.splat_births, true), "Splat source unavailable");
  auto* slot = cache.acquire();
  check(slot != nullptr, "No GPU submission slot is free for the export");
  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(slot->command, &begin) == VK_SUCCESS, "GPU command recording failed");
  std::string diagnostic;
  bool uploaded{};
  if (particles.splat_births)
    check(cache.prepare_splat_births(*slot, particles, diagnostic, uploaded), "Splat births could not be prepared");
  auto& previous = self.histories[particles.owner.handle()];
  check(cache.simulate(*slot, evaluated, previous),
        "The 3D particle simulation does not fit the GPU memory budget; reduce Maximum Particles");
  const auto& state = *slot->state;
  const double state_seconds = particles.completed_ticks
      ? std::as_const(particles.force_ticks)[particles.completed_ticks - 1].end
      : particles.simulation_start;

  // Every live particle as its look draws it.
  particles3d::ObjectReadback records;
  records.device = gpu.device;
  records.capacity = std::min(state.count, particles3d::kMaximumObjectRecords);
  records.record_words = particles3d::kObjectParticleRecordWords;
  records.every = true;
  const auto record_bytes = VkDeviceSize(records.capacity + 1) * records.record_words * sizeof(std::uint32_t);
  records.records = particles3d::allocate_object_records(gpu, record_bytes, self.budget);
  check(records.records != nullptr, "The exported particles do not fit the GPU staging budget; reduce Maximum Particles");
  check(cache.record_object_export(*slot, {slot, evaluated, state_seconds}, records, diagnostic), diagnostic);

  // The state channels and Trail rows, for the Trails' histories.
  const auto trail_words = particles3d::trail_words(particles);
  const auto channel_bytes = VkDeviceSize(kStateRows) * state.count * sizeof(std::uint32_t);
  const auto trail_bytes = VkDeviceSize(trail_words) * state.count * sizeof(std::uint32_t);
  particles3d::Buffer history;
  if (trail_bytes) {
    check(history.allocate(gpu, 16 + channel_bytes + trail_bytes, true, self.budget),
          "The particle Trails do not fit the GPU staging budget; reduce Maximum Particles");
    VkMemoryBarrier written{};
    written.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    written.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    written.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(slot->command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &written, 0, nullptr, 0, nullptr);
    const VkBufferCopy used{0, 0, 4};
    vkCmdCopyBuffer(slot->command, state.batches.buffer, history.buffer, 1, &used);
    const VkBufferCopy channels{0, 16, channel_bytes};
    vkCmdCopyBuffer(slot->command, state.channels.buffer, history.buffer, 1, &channels);
    const VkBufferCopy rows{0, 16 + channel_bytes, trail_bytes};
    vkCmdCopyBuffer(slot->command, state.trails.buffer, history.buffer, 1, &rows);
    VkMemoryBarrier host{};
    host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(slot->command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0,
                         nullptr, 0, nullptr);
  }
  check(vkEndCommandBuffer(slot->command) == VK_SUCCESS, "GPU command recording failed");
  VkSubmitInfo submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &slot->command;
  check(vkQueueSubmit(gpu.queue, 1, &submit, slot->fence) == VK_SUCCESS, "GPU submission failed");
  slot->pending = true;
  check(vkWaitForFences(gpu.device, 1, &slot->fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS, "The GPU stopped responding");

  const Placement world(particles.output_from_world), local(particles.output_from_local);
  void* mapped{};
  check(vkMapMemory(gpu.device, records.records->memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS,
        "GPU readback failed");
  {
    const auto* words = static_cast<const std::uint32_t*>(mapped);
    const auto stride = records.record_words;
    const auto count = std::min(words[0], records.capacity);
    result.particles.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
      const auto* record = words + std::size_t(index + 1) * stride;
      const auto value = [&](std::size_t word) { return double(std::bit_cast<float>(record[word])); };
      const auto& placement = (record[15] & 1U) != 0 ? local : world;
      Particle3DExportParticle particle;
      particle.position = placement.point(value(0), value(1), value(2));
      particle.velocity = placement.vector(value(16), value(17), value(18));
      particle.size = float(value(3) * placement.scale);
      particle.orientation = multiply(placement.rotation, {float(value(4)), float(value(5)), float(value(6)),
                                                           float(value(7))});
      particle.color = {float(value(8)), float(value(9)), float(value(10))};
      particle.opacity = float(value(11));
      particle.copy = record[12];
      particle.id = std::uint64_t(record[13]) | std::uint64_t(record[14]) << 32;
      particle.population = record[15] >> 8;
      particle.age = float(value(19));
      particle.life = float(value(20));
      if (!std::isfinite(particle.position[0] + particle.position[1] + particle.position[2])) continue;
      result.particles.push_back(particle);
    }
  }
  vkUnmapMemory(gpu.device, records.records->memory);
  // The GPU appends records in no particular order: by identity the export is reproducible.
  std::ranges::sort(result.particles, {}, &Particle3DExportParticle::id);

  if (trail_bytes) {
    check(vkMapMemory(gpu.device, history.memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS, "GPU readback failed");
    const auto* words = static_cast<const std::uint32_t*>(mapped);
    const std::size_t stride = state.count;
    const auto used = std::min<std::size_t>(words[0], stride);
    const auto* channels = words + 4;
    const auto* trails = channels + kStateRows * stride;
    const auto channel = [&](std::size_t row, std::size_t slot_index) {
      return double(std::bit_cast<float>(channels[row * stride + slot_index]));
    };
    const double now = particles.seconds;
    for (std::size_t i = 0; i < used; ++i) {
      const auto flags = channels[10 * stride + i];
      const double birth = channel(6, i), life = channel(7, i), age = now - birth;
      if ((flags & 2U) == 0 || !(age >= 0 && age < life)) continue;  // Living particles only.
      const auto population = (flags >> 2U) & 0x1fffffU;
      const auto& placement = (flags & 1U) != 0 ? local : world;
      const double travel = std::max(0.0, now - std::max(state_seconds, birth));
      const double head_x = channel(0, i) + channel(3, i) * travel;
      const double head_y = channel(1, i) + channel(4, i) * travel;
      const double head_z = channel(2, i) + channel(5, i) * travel;
      const auto id = std::uint64_t(channels[8 * stride + i]) | std::uint64_t(channels[9 * stride + i]) << 32;
      std::size_t row = 1;
      for (std::uint32_t t = 0; t < particles.trails.size(); ++t) {
        const auto& trail = particles.trails[t];
        const auto trail_row = row;
        row += 3 + 4 * std::size_t(trail.ring);
        if (!trail.populations.empty() &&
            (population >= trail.populations.size() || trail.populations[population] == 0))
          continue;
        const auto records_count = trails[trail_row * stride + i];
        if (records_count == 0 || trail.ring == 0) continue;
        if (std::bit_cast<float>(trails[(trail_row + 1) * stride + i]) != float(birth)) continue;
        const double cutoff = now - trail.length;
        if (!(trail.length > 0)) continue;
        const auto drawn = std::min({records_count, trail.ring, trail.points});
        Particle3DExportTrail exported;
        exported.id = id;
        exported.trail = t;
        const auto head = placement.point(head_x, head_y, head_z);
        exported.points.push_back({head[0], head[1], head[2], float(now)});
        std::array<double, 4> newer{head_x, head_y, head_z, now};
        for (std::uint32_t k = 0; k < drawn; ++k) {
          const auto at = (trail_row + 3) * stride + 4 * ((std::size_t((records_count - 1 - k) % trail.ring)) * stride + i);
          const std::array<double, 4> sample{std::bit_cast<float>(trails[at]), std::bit_cast<float>(trails[at + 1]),
                                             std::bit_cast<float>(trails[at + 2]), std::bit_cast<float>(trails[at + 3])};
          if (sample[3] >= cutoff) {
            const auto p = placement.point(sample[0], sample[1], sample[2]);
            exported.points.push_back({p[0], p[1], p[2], float(sample[3])});
            newer = sample;
            continue;
          }
          // One point interpolated at the cutoff, then the trail ends.
          if (newer[3] > cutoff) {
            const double share = (newer[3] - cutoff) / std::max(newer[3] - sample[3], 1e-30);
            const auto p = placement.point(newer[0] + (sample[0] - newer[0]) * share,
                                           newer[1] + (sample[1] - newer[1]) * share,
                                           newer[2] + (sample[2] - newer[2]) * share);
            exported.points.push_back({p[0], p[1], p[2], float(cutoff)});
          }
          break;
        }
        if (exported.points.size() >= 2) result.trails.push_back(std::move(exported));
      }
    }
    vkUnmapMemory(gpu.device, history.memory);
    std::ranges::sort(result.trails, [](const auto& a, const auto& b) {
      return a.trail != b.trail ? a.trail < b.trail : a.id < b.id;
    });
  }
  previous = slot->state;
  cache.remember(previous);
  return result;
}
}  // namespace vecto::renderer
