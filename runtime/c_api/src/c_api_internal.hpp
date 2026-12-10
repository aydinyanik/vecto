#pragma once

// Internal to the C API library (GAME-070): the handle types behind the opaque pointers of
// vecto_runtime.h, the allocator and the per-thread error message.

#include "vecto_runtime.h"

#include "vecto_runtime/instance.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <new>
#include <string_view>
#include <vector>

struct vrt_character {
  vecto_runtime::Character core;
  // Target index -> node index (vrt_character_target_node); sized at creation.
  std::vector<std::uint32_t> targets;
  // Instances made from this character and not destroyed yet.
  mutable std::atomic<std::uint32_t> instances{0};
};

struct vrt_instance {
  explicit vrt_instance(const vrt_character& owner_character)
      : owner(&owner_character), core(owner_character.core) {
    // GAME-061: room for the previous transforms, indices and draws of any pose.
    const vecto_runtime::Character& character = owner_character.core;
    last_world.reserve(character.node_count());
    last_indices.reserve(std::size_t(character.slot_count()) * 6 + std::size_t(character.mesh_triangle_count()) * 3);
    last_draws.reserve(character.slot_count());
  }

  const vrt_character* owner;
  vecto_runtime::Instance core;
  // GAME-061: one Pose, always the same object, so the core's sleep check can leave it as it
  // is when nothing changed (Instance::last_pose_changed). The previous transforms, indices
  // and draws are kept to tell which of them a new output changed.
  vecto_runtime::Pose output;
  std::vector<vecto_runtime::Affine> last_world;
  std::vector<std::uint32_t> last_indices;
  std::vector<vecto_runtime::DrawItem> last_draws;
  bool posed = false;
  double speed = 1.0;
  // Driven layers converted for the core; grows to the largest count seen.
  std::vector<vecto_runtime::DrivenLayer> driven;

  const vecto_runtime::Pose& pose() const noexcept {
    return output;
  }
};

namespace vrt_detail {

// Every allocation of the library (and on Windows shared builds, of the core) goes here.
void* allocate(std::size_t size, std::size_t alignment) noexcept;
void release(void* memory, std::size_t alignment) noexcept;

// Records `message` as this thread's last error ("function: message") and returns `code`.
vrt_result fail(vrt_result code, const char* function, std::string_view message) noexcept;

// Constructs a T in memory from allocate(); nullptr when the allocator fails.
template <class T, class... Args>
T* create(Args&&... args) noexcept {
  void* memory = allocate(sizeof(T), alignof(T));
  if (memory == nullptr) {
    return nullptr;
  }
  return ::new (memory) T(static_cast<Args&&>(args)...);
}

template <class T>
void destroy(T* object) noexcept {
  object->~T();
  release(object, alignof(T));
}

inline vrt_string string_of(std::string_view text) noexcept {
  return vrt_string{text.empty() ? nullptr : text.data(), static_cast<std::uint32_t>(text.size())};
}

// Checks an output struct's struct_size (at least the 0.1 size) and copies `value` into it,
// keeping the caller's struct_size.
template <class T>
bool write_sized(T* out, const T& value) noexcept {
  if (out->struct_size < sizeof(T)) {
    return false;
  }
  const std::uint32_t size = out->struct_size;
  std::memcpy(out, &value, sizeof(T));
  out->struct_size = size;
  return true;
}

// GAME-034: the shape table holds every clip, then every bounds shape (spec section 23).
// Count of clips (VRT_ELEMENT_CLIP) or bounds (VRT_ELEMENT_BOUNDS), and the shape-table index
// of the `index`-th of them.
inline std::uint32_t clip_count(const vecto_runtime::Character& core) noexcept {
  std::uint32_t count = 0;
  while (count < core.shape_count() &&
         core.shape(count).kind == static_cast<std::uint32_t>(vecto_runtime::ShapeKind::clip)) {
    ++count;
  }
  return count;
}

inline std::uint32_t shape_index(const vecto_runtime::Character& core, bool bounds, std::uint32_t index) noexcept {
  return bounds ? clip_count(core) + index : index;
}

}  // namespace vrt_detail

// Argument checks shared by the functions: each returns from the calling function.
#define VRT_REQUIRE(condition, function, message)                                     \
  do {                                                                                \
    if (!(condition)) {                                                               \
      return ::vrt_detail::fail(VRT_ERROR_INVALID_ARGUMENT, function, message);       \
    }                                                                                 \
  } while (false)

#define VRT_REQUIRE_INDEX(index, count, function, what)                               \
  do {                                                                                \
    if ((index) >= (count)) {                                                         \
      return ::vrt_detail::fail(VRT_ERROR_OUT_OF_RANGE, function, what " index out of range"); \
    }                                                                                 \
  } while (false)
