#pragma once
#include "vecto/core/document_primitives.hpp"
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {
struct KeyframeCommitFeedback final {
  std::uint64_t revision{};
  std::vector<Uuid> moved_owners;
  std::chrono::steady_clock::time_point inserted_at{};
  std::optional<std::chrono::steady_clock::time_point> previous_inserted_at;
};
} // namespace vecto::core
