#pragma once
// The pieces the canvas path tracer (product_canvas_path_tracer.cpp) and the 3D Preview
// panel's tracer (material_preview_tracer.cpp) share: the render worker on the shared
// canvas device's memory budget, and the CUDA-Vulkan presentation ring its NVIDIA
// frames are written into. Built only with the path tracer (VECTO_HAS_SOLID_RENDER).
#include "solid/render/scheduler.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace vecto::renderer::linux_platform {
class SolidPresentRing;
}

namespace vecto::ui::windows {

struct PathTracerWorker final {
  std::unique_ptr<solid::Scheduler> scheduler;
  // The presenter's Vulkan device, when known.
  std::optional<std::array<unsigned char, 16>> device_uuid;
  // CUDA can write presentation ring images on that device (otherwise frames arrive as host pixels).
  bool interop{};
};

// A worker charging the shared canvas device's render budget. Throws when the shared
// canvas context or its budget is unavailable.
[[nodiscard]] PathTracerWorker make_path_tracer_worker();

struct PathTracerRing final {
  std::shared_ptr<renderer::linux_platform::SolidPresentRing> ring;  // The presenter's side.
  std::shared_ptr<solid::PresentRing> exported;                       // The worker's side.
};

// A presentation ring of `width` x `height` identified by `id` (never zero), its staging
// images charged to `budget`. Empty, with `error` set, when the device cannot export it.
[[nodiscard]] std::optional<PathTracerRing> make_path_tracer_ring(unsigned width, unsigned height, std::uint64_t id,
    const std::array<unsigned char, 16>& device, const std::shared_ptr<solid::RenderBudget>& budget,
    std::string& error);

}  // namespace vecto::ui::windows
