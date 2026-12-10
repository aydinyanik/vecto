#pragma once

#include <cstddef>
#include <span>

namespace vecto::renderer::spectral {
// Generated from the shared Vulkan GLSL via SPIRV-Cross and DXC. Desktop builds
// consume validated SM 6.0 DXIL and require neither compiler at runtime.
[[nodiscard]] std::span<const std::byte> spectral_trace_dxil() noexcept;
[[nodiscard]] std::span<const std::byte> spectral_vertex_dxil() noexcept;
[[nodiscard]] std::span<const std::byte> spectral_fragment_dxil() noexcept;
}
