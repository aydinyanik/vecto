#include "path_tracer_worker.hpp"

#include "../../renderer/linux/linux_vulkan_context.hpp"
#include "../../renderer/linux/linux_vulkan_devices.hpp"
#include "../../renderer/linux/solid_vulkan_interop.hpp"

#include <stdexcept>

namespace vecto::ui::windows {

PathTracerWorker make_path_tracer_worker() {
  PathTracerWorker worker;
  worker.device_uuid = renderer::linux_platform::shared_device_uuid();
  worker.interop = worker.device_uuid && renderer::linux_platform::external_interop_available();
  std::string error;
  const auto context = renderer::linux_platform::shared_canvas_context(error);
  if (!context) throw std::runtime_error(error);
  const auto devices = renderer::find_vulkan_devices(*context->context);
  if (!devices || !devices->render_budget) throw std::runtime_error("Canvas render budget unavailable");
  worker.scheduler = std::make_unique<solid::Scheduler>(context->caches.render_budget(devices->render_budget));
  return worker;
}

std::optional<PathTracerRing> make_path_tracer_ring(unsigned width, unsigned height, std::uint64_t id,
    const std::array<unsigned char, 16>& device, const std::shared_ptr<solid::RenderBudget>& budget,
    std::string& error) {
  using renderer::linux_platform::SolidPresentRing;
  std::shared_ptr<SolidPresentRing> ring = SolidPresentRing::create(width, height, error,
      [budget](std::size_t bytes) { return budget->reserve(solid::RenderAllocation::staging, bytes); });
  if (!ring) return std::nullopt;
  auto exported = std::make_shared<solid::PresentRing>();
  exported->id = id;
  exported->width = width;
  exported->height = height;
  exported->device_uuid = device;
  for (unsigned n = 0; n < SolidPresentRing::kSlots; ++n) {
    auto slot = ring->export_slot(n);
    if (!slot) {
      error = "Export of the presentation ring failed";
      return std::nullopt;
    }
    exported->handles.push_back({slot->image.memory_fd, slot->image.bytes, slot->image.dedicated, slot->ready_fd,
                                 slot->released_fd, slot->image.allocation});
  }
  return PathTracerRing{std::move(ring), std::move(exported)};
}

}  // namespace vecto::ui::windows
