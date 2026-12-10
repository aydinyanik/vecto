#pragma once
// Connects the core dense matcher (RoMa v2) to vecto-depth-worker --roma.
#include "depth_ai_estimator.hpp"
#include <memory>

namespace vecto::application {
// Publishes the first installed dense matcher model (by id), or none.
void install_dense_matcher_provider(const std::shared_ptr<const DepthAiInstallation>& installation);
} // namespace vecto::application
