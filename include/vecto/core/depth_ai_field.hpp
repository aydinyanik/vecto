#pragma once
// The authored part of a Depth (AI) Field: which model reads its source. The model is an
// analysis input, so it is not animatable.
#include <cstddef>
#include <string_view>
namespace vecto::core {
inline constexpr std::string_view kDefaultDepthAiModel = "video-depth-anything-small";
inline constexpr std::string_view kFieldDepthAiModel = "field.depth_ai.model";
inline constexpr std::size_t kMaxDepthAiModelIdBytes = 128;
// Ids are lowercase letters, digits and hyphens, as they also name install folders.
[[nodiscard]] constexpr bool valid_depth_ai_model_id(std::string_view id) noexcept {
  if (id.empty() || id.size() > kMaxDepthAiModelIdBytes) return false;
  for (const char c : id) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}
} // namespace vecto::core
