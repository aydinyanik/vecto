#pragma once
#include "vecto/application/print_plan.hpp"
#include <stop_token>

namespace vecto::application {
// Shapes job annotations into physical-point paths through the normal text engine.
// Existing paths are retained when extracting a test sheet from a captured job.
void prepare_print_labels(std::span<PrintPlacement>, std::stop_token);
}
