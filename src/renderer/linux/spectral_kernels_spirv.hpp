#pragma once
#include <cstdint>
#include <span>
namespace vecto::renderer::spectral {
enum class Kernel { trace, vertex, fragment };
[[nodiscard]] std::span<const std::uint32_t> kernel_spirv(Kernel) noexcept;
}
