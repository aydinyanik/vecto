// GAME-070: posing, the "changed" result, vertex output into caller-owned buffers, bounds and
// hit tests on the last pose.

#include "c_api_internal.hpp"

#include <algorithm>
#include <span>

namespace {

using vecto_runtime::DrawItem;
using vecto_runtime::Pose;
using vecto_runtime::Vertex;

template <class T>
bool same_bytes(std::span<const T> a, std::span<const T> b) noexcept {
  return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size_bytes()) == 0);
}

// GAME-061: what a new output changed against the previous one. The core wrote new output
// (Instance::last_pose_changed), so the vertices count as changed; transforms, indices and
// draws are compared with the copies of the previous output, then copied (within the room
// reserved at creation: no allocation).
std::uint32_t changes(vrt_instance& instance) noexcept {
  const Pose& now = instance.output;
  std::uint32_t flags = VRT_CHANGED_VERTICES;
  if (!same_bytes(now.indices(), std::span<const std::uint32_t>(instance.last_indices)) ||
      !same_bytes(now.draws(), std::span<const DrawItem>(instance.last_draws))) {
    flags |= VRT_CHANGED_INDICES;
    instance.last_indices.assign(now.indices().begin(), now.indices().end());
    instance.last_draws.assign(now.draws().begin(), now.draws().end());
  }
  if (!same_bytes(now.world(), std::span<const vecto_runtime::Affine>(instance.last_world))) {
    flags |= VRT_CHANGED_TRANSFORMS;
    instance.last_world.assign(now.world().begin(), now.world().end());
  }
  return flags;
}

// Poses one instance and returns its VRT_CHANGED_* bits against its previous pose.
std::uint32_t pose_instance(vrt_instance& instance) {
  // GAME-061: the core's own result: nothing ran and the output is as it was, or a new output.
  instance.core.pose(instance.output);
  std::uint32_t flags = 0;
  if (!instance.posed) {
    flags = VRT_CHANGED_VERTICES | VRT_CHANGED_INDICES | VRT_CHANGED_TRANSFORMS;
    (void)changes(instance);  // remember the first output
  } else if (instance.core.last_pose_changed()) {
    flags = changes(instance);
  }
  instance.posed = true;
  return flags;
}

// Draw ranges: consecutive draws with the same page and blend mode whose indices follow on.
template <class Visit>
std::uint32_t visit_ranges(const Pose& pose, Visit&& visit) noexcept {
  std::uint32_t count = 0;
  vrt_draw_range range{};
  bool open = false;
  for (const DrawItem& draw : pose.draws()) {
    const auto blend = static_cast<std::uint32_t>(draw.blend);
    if (open && range.page == draw.page && range.blend == blend &&
        range.first_index + range.index_count == draw.first_index) {
      range.index_count += draw.index_count;
      continue;
    }
    if (open) {
      visit(count++, range);
    }
    range = vrt_draw_range{draw.page, blend, draw.first_index, draw.index_count};
    open = true;
  }
  if (open) {
    visit(count++, range);
  }
  return count;
}

std::uint32_t range_count(const Pose& pose) noexcept {
  return visit_ranges(pose, [](std::uint32_t, const vrt_draw_range&) {});
}

// Writes `value` at `destination` (any alignment).
template <class T>
void put(std::uint8_t* destination, const T& value) noexcept {
  std::memcpy(destination, &value, sizeof(T));
}

std::uint8_t unorm8(float value) noexcept {
  const float clamped = std::clamp(value, 0.0f, 1.0f);
  return static_cast<std::uint8_t>(clamped * 255.0f + 0.5f);
}

bool fits(std::uint32_t offset, std::uint32_t size, std::uint32_t stride) noexcept {
  return offset == VRT_SKIP || (offset <= stride && size <= stride - offset);
}

// Inside or on the edge of the triangle (either winding).
bool in_triangle(double px, double py, const Vertex& p0, const Vertex& p1, const Vertex& p2) noexcept {
  const double d1 = (px - p1.x) * (p0.y - p1.y) - (p0.x - p1.x) * (py - p1.y);
  const double d2 = (px - p2.x) * (p1.y - p2.y) - (p1.x - p2.x) * (py - p2.y);
  const double d3 = (px - p0.x) * (p2.y - p0.y) - (p2.x - p0.x) * (py - p0.y);
  const bool negative = d1 < 0.0 || d2 < 0.0 || d3 < 0.0;
  const bool positive = d1 > 0.0 || d2 > 0.0 || d3 > 0.0;
  return !(negative && positive);
}

bool draw_hit(const Pose& pose, const DrawItem& draw, double x, double y) noexcept {
  const auto vertices = pose.vertices();
  const auto indices = pose.indices();
  for (std::uint32_t corner = 0; corner + 2 < draw.index_count; corner += 3) {
    const Vertex& p0 = vertices[indices[draw.first_index + corner]];
    const Vertex& p1 = vertices[indices[draw.first_index + corner + 1]];
    const Vertex& p2 = vertices[indices[draw.first_index + corner + 2]];
    if (p0.a <= 0.0f && p1.a <= 0.0f && p2.a <= 0.0f) {
      continue;
    }
    if (in_triangle(x, y, p0, p1, p2)) {
      return true;
    }
  }
  return false;
}

}  // namespace

extern "C" {

vrt_result VRT_CALL vrt_instance_pose(vrt_instance* instance, uint32_t* changed) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_pose", "instance is NULL");
  const std::uint32_t flags = pose_instance(*instance);
  if (changed != nullptr) {
    *changed = flags;
  }
  return VRT_OK;
}

// LEFTOVERS-1: the core's pose_jobs (pose_batch.hpp) for C callers, with each job's changed bits.
vrt_result VRT_CALL vrt_pose_jobs(vrt_instance* const* instances, uint32_t job_count, uint32_t first, uint32_t count,
                                  uint32_t* changed) {
  constexpr const char* kFunction = "vrt_pose_jobs";
  VRT_REQUIRE(instances != nullptr || job_count == 0, kFunction, "instances is NULL");
  const std::uint32_t end = first < job_count ? first + std::min(count, job_count - first) : first;
  for (std::uint32_t index = first; index < end; ++index) {
    VRT_REQUIRE(instances[index] != nullptr, kFunction, "an instance of the range is NULL");
  }
  for (std::uint32_t index = first; index < end; ++index) {
    const std::uint32_t flags = pose_instance(*instances[index]);
    if (changed != nullptr) {
      changed[index] = flags;
    }
  }
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_output_sizes(const vrt_instance* instance, vrt_output_sizes* out) {
  constexpr const char* kFunction = "vrt_instance_get_output_sizes";
  VRT_REQUIRE(instance != nullptr && out != nullptr, kFunction, "instance or out is NULL");
  const Pose& pose = instance->pose();
  vrt_output_sizes value{};
  value.vertex_count = static_cast<std::uint32_t>(pose.vertices().size());
  value.index_count = static_cast<std::uint32_t>(pose.indices().size());
  value.draw_count = static_cast<std::uint32_t>(pose.draws().size());
  value.range_count = range_count(pose);
  value.node_count = instance->owner->core.node_count();
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_write_vertices(const vrt_instance* instance, const vrt_vertex_layout* layout,
                                                void* destination, uint32_t capacity, uint32_t* count) {
  constexpr const char* kFunction = "vrt_instance_write_vertices";
  VRT_REQUIRE(instance != nullptr && layout != nullptr && count != nullptr, kFunction,
              "instance, layout or count is NULL");
  VRT_REQUIRE(destination != nullptr || capacity == 0, kFunction, "destination is NULL");
  const vrt_vertex_layout& l = *layout;
  VRT_REQUIRE(l.struct_size >= sizeof(vrt_vertex_layout), kFunction, "layout struct_size is too small");
  VRT_REQUIRE(l.stride > 0, kFunction, "stride is 0");
  VRT_REQUIRE(l.position_offset == VRT_SKIP || l.position_components == 2 || l.position_components == 3, kFunction,
              "position_components must be 2 or 3");
  VRT_REQUIRE(l.color_format == VRT_COLOR_FLOAT4 || l.color_format == VRT_COLOR_RGBA8, kFunction,
              "unknown color_format");
  VRT_REQUIRE((l.flags & ~(VRT_LAYOUT_FLIP_Y | VRT_LAYOUT_FLIP_V)) == 0, kFunction, "unknown flags");
  const std::uint32_t color_size = l.color_format == VRT_COLOR_FLOAT4 ? 16u : 4u;
  VRT_REQUIRE(fits(l.position_offset, l.position_components * 4u, l.stride) && fits(l.uv_offset, 8u, l.stride) &&
                  fits(l.color_offset, color_size, l.stride),
              kFunction, "an attribute does not fit in the stride");
  const auto vertices = instance->pose().vertices();
  const auto needed = static_cast<std::uint32_t>(vertices.size());
  if (needed > capacity) {
    *count = needed;
    return vrt_detail::fail(VRT_ERROR_BUFFER_TOO_SMALL, kFunction, "capacity is below the vertex count");
  }
  const bool flip_y = (l.flags & VRT_LAYOUT_FLIP_Y) != 0;
  const bool flip_v = (l.flags & VRT_LAYOUT_FLIP_V) != 0;
  auto* bytes = static_cast<std::uint8_t*>(destination);
  for (std::uint32_t index = 0; index < needed; ++index) {
    const Vertex& vertex = vertices[index];
    std::uint8_t* at = bytes + static_cast<std::size_t>(index) * l.stride;
    if (l.position_offset != VRT_SKIP) {
      put(at + l.position_offset, vertex.x);
      put(at + l.position_offset + 4, flip_y ? -vertex.y : vertex.y);
      if (l.position_components == 3) {
        put(at + l.position_offset + 8, 0.0f);
      }
    }
    if (l.uv_offset != VRT_SKIP) {
      put(at + l.uv_offset, vertex.u);
      put(at + l.uv_offset + 4, flip_v ? 1.0f - vertex.v : vertex.v);
    }
    if (l.color_offset != VRT_SKIP) {
      if (l.color_format == VRT_COLOR_FLOAT4) {
        const float color[4] = {vertex.r, vertex.g, vertex.b, vertex.a};
        put(at + l.color_offset, color);
      } else {
        const std::uint8_t color[4] = {unorm8(vertex.r), unorm8(vertex.g), unorm8(vertex.b), unorm8(vertex.a)};
        put(at + l.color_offset, color);
      }
    }
  }
  *count = needed;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_write_indices(const vrt_instance* instance, void* destination, uint32_t index_size,
                                               uint32_t capacity, uint32_t* count) {
  constexpr const char* kFunction = "vrt_instance_write_indices";
  VRT_REQUIRE(instance != nullptr && count != nullptr, kFunction, "instance or count is NULL");
  VRT_REQUIRE(destination != nullptr || capacity == 0, kFunction, "destination is NULL");
  VRT_REQUIRE(index_size == 2 || index_size == 4, kFunction, "index_size must be 2 or 4");
  const Pose& pose = instance->pose();
  const auto indices = pose.indices();
  const auto needed = static_cast<std::uint32_t>(indices.size());
  if (index_size == 2 && pose.vertices().size() > 65536u) {
    return vrt_detail::fail(VRT_ERROR_OUT_OF_RANGE, kFunction, "more than 65536 vertices for 16-bit indices");
  }
  if (needed > capacity) {
    *count = needed;
    return vrt_detail::fail(VRT_ERROR_BUFFER_TOO_SMALL, kFunction, "capacity is below the index count");
  }
  auto* bytes = static_cast<std::uint8_t*>(destination);
  if (index_size == 4) {
    if (needed > 0) {
      std::memcpy(bytes, indices.data(), indices.size_bytes());
    }
  } else {
    for (std::uint32_t index = 0; index < needed; ++index) {
      put(bytes + static_cast<std::size_t>(index) * 2, static_cast<std::uint16_t>(indices[index]));
    }
  }
  *count = needed;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_write_draws(const vrt_instance* instance, vrt_draw* destination, uint32_t capacity,
                                             uint32_t* count) {
  constexpr const char* kFunction = "vrt_instance_write_draws";
  VRT_REQUIRE(instance != nullptr && count != nullptr, kFunction, "instance or count is NULL");
  VRT_REQUIRE(destination != nullptr || capacity == 0, kFunction, "destination is NULL");
  const auto draws = instance->pose().draws();
  const auto needed = static_cast<std::uint32_t>(draws.size());
  if (needed > capacity) {
    *count = needed;
    return vrt_detail::fail(VRT_ERROR_BUFFER_TOO_SMALL, kFunction, "capacity is below the draw count");
  }
  for (std::uint32_t index = 0; index < needed; ++index) {
    const DrawItem& draw = draws[index];
    destination[index] = vrt_draw{draw.slot,  draw.attachment, draw.page, static_cast<std::uint32_t>(draw.blend),
                                  draw.first_index, draw.index_count};
  }
  *count = needed;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_write_draw_ranges(const vrt_instance* instance, vrt_draw_range* destination,
                                                   uint32_t capacity, uint32_t* count) {
  constexpr const char* kFunction = "vrt_instance_write_draw_ranges";
  VRT_REQUIRE(instance != nullptr && count != nullptr, kFunction, "instance or count is NULL");
  VRT_REQUIRE(destination != nullptr || capacity == 0, kFunction, "destination is NULL");
  const Pose& pose = instance->pose();
  const std::uint32_t needed = range_count(pose);
  if (needed > capacity) {
    *count = needed;
    return vrt_detail::fail(VRT_ERROR_BUFFER_TOO_SMALL, kFunction, "capacity is below the range count");
  }
  visit_ranges(pose, [&](std::uint32_t index, const vrt_draw_range& range) { destination[index] = range; });
  *count = needed;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_pose_bounds(const vrt_instance* instance, vrt_bounds* out) {
  VRT_REQUIRE(instance != nullptr && out != nullptr, "vrt_instance_get_pose_bounds", "instance or out is NULL");
  const Pose& pose = instance->pose();
  vrt_bounds bounds{0.0f, 0.0f, 0.0f, 0.0f, 1};
  const auto vertices = pose.vertices();
  const auto indices = pose.indices();
  for (const DrawItem& draw : pose.draws()) {
    for (std::uint32_t index = draw.first_index; index < draw.first_index + draw.index_count; ++index) {
      const Vertex& vertex = vertices[indices[index]];
      if (bounds.empty != 0) {
        bounds = vrt_bounds{vertex.x, vertex.y, vertex.x, vertex.y, 0};
        continue;
      }
      bounds.min_x = std::min(bounds.min_x, vertex.x);
      bounds.min_y = std::min(bounds.min_y, vertex.y);
      bounds.max_x = std::max(bounds.max_x, vertex.x);
      bounds.max_y = std::max(bounds.max_y, vertex.y);
    }
  }
  *out = bounds;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_hit_test(const vrt_instance* instance, double x, double y, vrt_hit* out,
                                          uint32_t capacity, uint32_t* count) {
  constexpr const char* kFunction = "vrt_instance_hit_test";
  VRT_REQUIRE(instance != nullptr && count != nullptr, kFunction, "instance or count is NULL");
  VRT_REQUIRE(out != nullptr || capacity == 0, kFunction, "out is NULL");
  const Pose& pose = instance->pose();
  const auto draws = pose.draws();
  std::uint32_t hits = 0;
  std::uint32_t last_slot = VRT_NONE;
  // Back to front in the pose, so the topmost draw is the last one.
  for (std::size_t item = draws.size(); item-- > 0;) {
    const DrawItem& draw = draws[item];
    if (draw.slot == last_slot || !draw_hit(pose, draw, x, y)) {
      continue;
    }
    last_slot = draw.slot;
    if (hits < capacity) {
      out[hits] = vrt_hit{draw.slot, draw.attachment, static_cast<std::uint32_t>(item), VRT_HIT_DRAWN};
    }
    ++hits;
  }
  *count = hits;
  return VRT_OK;
}

}  // extern "C"
