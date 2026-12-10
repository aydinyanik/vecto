// GAME-070: library-wide functions of the C API: versions, results, the per-thread last
// error and the allocator hook.

#include "c_api_internal.hpp"

#include "vecto_runtime/format.hpp"

#include <cstdlib>

#if defined(_WIN32)
#include <malloc.h>
#endif

namespace {

std::atomic<bool> g_allocator_used{false};
vrt_allocator g_allocator{};  // allocate == nullptr: the default below

thread_local char g_last_error[512] = {};

// What the platform's malloc guarantees, as its default operator new relies on.
constexpr std::size_t kDefaultAlignment = __STDCPP_DEFAULT_NEW_ALIGNMENT__;

void* default_allocate(std::size_t size, std::size_t alignment) noexcept {
  if (size == 0) {
    size = 1;
  }
  if (alignment <= kDefaultAlignment) {
    return std::malloc(size);
  }
#if defined(_WIN32)
  return _aligned_malloc(size, alignment);
#else
  void* memory = nullptr;
  return posix_memalign(&memory, alignment, size) == 0 ? memory : nullptr;
#endif
}

void default_release(void* memory, std::size_t alignment) noexcept {
#if defined(_WIN32)
  if (alignment > kDefaultAlignment) {
    _aligned_free(memory);
    return;
  }
#else
  (void)alignment;
#endif
  std::free(memory);
}

void append(char* buffer, std::size_t capacity, std::size_t& used, std::string_view text) noexcept {
  const std::size_t room = capacity - 1 - used;
  const std::size_t length = text.size() < room ? text.size() : room;
  std::memcpy(buffer + used, text.data(), length);
  used += length;
  buffer[used] = '\0';
}

}  // namespace

namespace vrt_detail {

void* allocate(std::size_t size, std::size_t alignment) noexcept {
  g_allocator_used.store(true, std::memory_order_relaxed);
  if (alignment < kDefaultAlignment) {
    alignment = kDefaultAlignment;
  }
  if (g_allocator.allocate != nullptr) {
    return g_allocator.allocate(g_allocator.user, size == 0 ? 1 : size, alignment);
  }
  return default_allocate(size, alignment);
}

void release(void* memory, std::size_t alignment) noexcept {
  if (memory == nullptr) {
    return;
  }
  if (alignment < kDefaultAlignment) {
    alignment = kDefaultAlignment;
  }
  if (g_allocator.allocate != nullptr) {
    g_allocator.release(g_allocator.user, memory, alignment);
    return;
  }
  default_release(memory, alignment);
}

vrt_result fail(vrt_result code, const char* function, std::string_view message) noexcept {
  std::size_t used = 0;
  g_last_error[0] = '\0';
  append(g_last_error, sizeof(g_last_error), used, function);
  append(g_last_error, sizeof(g_last_error), used, ": ");
  append(g_last_error, sizeof(g_last_error), used, message);
  return code;
}

}  // namespace vrt_detail

extern "C" {

uint32_t VRT_CALL vrt_library_version(void) {
  return VRT_VERSION;
}

vrt_result VRT_CALL vrt_format_version(uint32_t* major, uint32_t* minor) {
  VRT_REQUIRE(major != nullptr && minor != nullptr, "vrt_format_version", "major or minor is NULL");
  *major = vecto_runtime::kFormatMajor;
  *minor = vecto_runtime::kFormatMinor;
  return VRT_OK;
}

uint64_t VRT_CALL vrt_feature_bits(void) {
  return vecto_runtime::kKnownFeatures;
}

const char* VRT_CALL vrt_feature_name(uint32_t bit) {
  // feature_name() returns views of string literals, so data() is NUL-terminated.
  const std::string_view name = bit < 64 ? vecto_runtime::feature_name(bit) : std::string_view();
  return name.empty() ? "" : name.data();
}

const char* VRT_CALL vrt_result_name(vrt_result result) {
  switch (result) {
    case VRT_OK:
      return "VRT_OK";
    case VRT_ERROR_INVALID_ARGUMENT:
      return "VRT_ERROR_INVALID_ARGUMENT";
    case VRT_ERROR_OUT_OF_RANGE:
      return "VRT_ERROR_OUT_OF_RANGE";
    case VRT_ERROR_NOT_FOUND:
      return "VRT_ERROR_NOT_FOUND";
    case VRT_ERROR_BUFFER_TOO_SMALL:
      return "VRT_ERROR_BUFFER_TOO_SMALL";
    case VRT_ERROR_OUT_OF_MEMORY:
      return "VRT_ERROR_OUT_OF_MEMORY";
    case VRT_ERROR_STATE:
      return "VRT_ERROR_STATE";
    case VRT_ERROR_TRUNCATED:
      return "VRT_ERROR_TRUNCATED";
    case VRT_ERROR_BAD_MAGIC:
      return "VRT_ERROR_BAD_MAGIC";
    case VRT_ERROR_UNSUPPORTED_VERSION:
      return "VRT_ERROR_UNSUPPORTED_VERSION";
    case VRT_ERROR_UNSUPPORTED_FEATURE:
      return "VRT_ERROR_UNSUPPORTED_FEATURE";
    case VRT_ERROR_CORRUPT:
      return "VRT_ERROR_CORRUPT";
    case VRT_ERROR_CHECKSUM_MISMATCH:
      return "VRT_ERROR_CHECKSUM_MISMATCH";
    case VRT_ERROR_MISSING_CHUNK:
      return "VRT_ERROR_MISSING_CHUNK";
    case VRT_ERROR_INVALID_DATA:
      return "VRT_ERROR_INVALID_DATA";
    default:
      return "VRT_ERROR_UNKNOWN";
  }
}

const char* VRT_CALL vrt_last_error(void) {
  return g_last_error;
}

vrt_result VRT_CALL vrt_set_allocator(const vrt_allocator* allocator) {
  if (g_allocator_used.load(std::memory_order_relaxed)) {
    return vrt_detail::fail(VRT_ERROR_STATE, "vrt_set_allocator", "the library has already allocated");
  }
  if (allocator == nullptr) {
    g_allocator = vrt_allocator{};
    return VRT_OK;
  }
  VRT_REQUIRE(allocator->struct_size >= sizeof(vrt_allocator), "vrt_set_allocator", "struct_size is too small");
  VRT_REQUIRE(allocator->allocate != nullptr && allocator->release != nullptr, "vrt_set_allocator",
              "allocate or release is NULL");
  g_allocator = *allocator;
  g_allocator.struct_size = sizeof(vrt_allocator);
  return VRT_OK;
}

}  // extern "C"

// Windows shared library: every allocation of this module, the core's containers
// included, goes through the hook. A DLL's replacement of the global operator new applies
// to that DLL only, so the host program is not affected. Elsewhere the program's own
// operator new stays in charge (a static library must not replace it, and an ELF or
// Mach-O shared library would interpose it process-wide).
#if defined(VRT_ROUTE_ALL_ALLOCATIONS)

namespace {

void* must_allocate(std::size_t size, std::size_t alignment) noexcept {
  void* memory = vrt_detail::allocate(size, alignment);
  if (memory == nullptr) {
    std::abort();  // the core is built without exceptions: out of memory is fatal
  }
  return memory;
}

}  // namespace

void* operator new(std::size_t size) {
  return must_allocate(size, kDefaultAlignment);
}
void* operator new[](std::size_t size) {
  return must_allocate(size, kDefaultAlignment);
}
void* operator new(std::size_t size, std::align_val_t alignment) {
  return must_allocate(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
  return must_allocate(size, static_cast<std::size_t>(alignment));
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  return vrt_detail::allocate(size, kDefaultAlignment);
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  return vrt_detail::allocate(size, kDefaultAlignment);
}
void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  return vrt_detail::allocate(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  return vrt_detail::allocate(size, static_cast<std::size_t>(alignment));
}

void operator delete(void* memory) noexcept {
  vrt_detail::release(memory, kDefaultAlignment);
}
void operator delete[](void* memory) noexcept {
  vrt_detail::release(memory, kDefaultAlignment);
}
void operator delete(void* memory, std::size_t) noexcept {
  vrt_detail::release(memory, kDefaultAlignment);
}
void operator delete[](void* memory, std::size_t) noexcept {
  vrt_detail::release(memory, kDefaultAlignment);
}
void operator delete(void* memory, std::align_val_t alignment) noexcept {
  vrt_detail::release(memory, static_cast<std::size_t>(alignment));
}
void operator delete[](void* memory, std::align_val_t alignment) noexcept {
  vrt_detail::release(memory, static_cast<std::size_t>(alignment));
}
void operator delete(void* memory, std::size_t, std::align_val_t alignment) noexcept {
  vrt_detail::release(memory, static_cast<std::size_t>(alignment));
}
void operator delete[](void* memory, std::size_t, std::align_val_t alignment) noexcept {
  vrt_detail::release(memory, static_cast<std::size_t>(alignment));
}
void operator delete(void* memory, const std::nothrow_t&) noexcept {
  vrt_detail::release(memory, kDefaultAlignment);
}
void operator delete[](void* memory, const std::nothrow_t&) noexcept {
  vrt_detail::release(memory, kDefaultAlignment);
}
void operator delete(void* memory, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  vrt_detail::release(memory, static_cast<std::size_t>(alignment));
}
void operator delete[](void* memory, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  vrt_detail::release(memory, static_cast<std::size_t>(alignment));
}

#endif  // VRT_ROUTE_ALL_ALLOCATIONS
