#pragma once
#include "vecto/application/output.hpp"
#include "vecto/core/resource_budget.hpp"

namespace vecto::renderer {
struct OutputPreview final {
  core::ResourceBudget::Lease memory;
  std::vector<std::uint8_t> png;
  core::Document sampled;
};
// Dedicated worker only; owns its Ganesh context and reads only this capture.
[[nodiscard]] OutputPreview render_output_preview(application::OutputSnapshot&, std::stop_token);
}
