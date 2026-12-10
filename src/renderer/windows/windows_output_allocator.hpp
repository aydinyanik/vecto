#pragma once
#include "include/gpu/ganesh/d3d/GrD3DTypes.h"
#include <cstddef>
namespace vecto::core { class ResourceBudget; }

namespace vecto::renderer {
inline constexpr std::size_t kOutputPreferredSmallHeapBytes = 8ULL * 1024 * 1024;
// Output-only pool preference, not an output/resource size cap. Host-visible
// buffers and small textures use smaller pools. Device-local allocations above
// half this preference keep Ganesh's original pool/aliasing policy.
// The adapter and all allocation/alias tokens belong to the output thread.
[[nodiscard]] sk_sp<GrD3DMemoryAllocator> make_output_allocator(
    IDXGIAdapter*, ID3D12Device*, std::size_t preferred_small_heap_bytes,
    const core::ResourceBudget* budget = nullptr);
}
