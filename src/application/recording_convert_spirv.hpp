#pragma once
#include <cstdint>
#include <span>
namespace vecto::application {
std::span<const std::uint32_t> recording_convert_spirv() noexcept;
}
