#pragma once
#include "vecto/core/alembic_source.hpp"
#include <filesystem>
#include <stop_token>

namespace vecto::alembic {
struct ReadLimits final {
  std::size_t bytes{256 * 1024 * 1024};
  std::size_t paths{100000};
  std::size_t samples{2000000};
};
// Worker-only. Enumerates schema metadata, extracts cameras and required ancestors,
// checks the fingerprint before/after extraction, then closes every archive handle.
// Failure/cancellation throws; callers publish only the complete immutable result.
[[nodiscard]] std::shared_ptr<const core::AlembicSource> read_cameras(
    const std::filesystem::path&, std::stop_token = {}, ReadLimits = {});
[[nodiscard]] std::string fingerprint(const std::filesystem::path&);
} // namespace vecto::alembic
