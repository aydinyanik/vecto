#pragma once
// Connects the core feature matcher (ALIKED + LightGlue) to vecto-depth-worker --aliked.
#include "depth_ai_estimator.hpp"
#include <memory>

namespace vecto::application {
// Publishes the first installed feature matcher model (by id), or none.
void install_feature_matcher_provider(const std::shared_ptr<const DepthAiInstallation>& installation);
} // namespace vecto::application
