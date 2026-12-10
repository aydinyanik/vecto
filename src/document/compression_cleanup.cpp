#include "vecto/core/compression_cleanup.hpp"
#include <cmath>
namespace vecto::core {
void apply_compression_cleanup_patch(CompressionCleanupSettings& value, const CompressionCleanupPatch& patch) {
  for (const auto& field : kCompressionCleanupParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_compression_cleanup(const CompressionCleanupSettings& value) noexcept {
  for (const auto& field : kCompressionCleanupParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
