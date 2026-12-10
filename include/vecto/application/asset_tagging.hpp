#pragma once

#include <string>
#include <vector>

namespace vecto::application {
struct AssetTagScore final {
  std::string tag;
  float score{};  // Similarity/ranking score, not a calibrated probability.
  friend bool operator==(const AssetTagScore&, const AssetTagScore&) = default;
};
struct AssetTagDecision final {
  std::string tag;
  bool accepted{};
  std::string model_name;
  std::string model_key;
  friend bool operator==(const AssetTagDecision&, const AssetTagDecision&) = default;
};
struct AssetTagging final {
  std::string source_digest;
  std::string model_key;
  std::string model_name;
  std::vector<AssetTagScore> suggestions;
  // Reviewed intent survives a changed image or model, independently of predictions.
  std::vector<AssetTagDecision> decisions;
  friend bool operator==(const AssetTagging&, const AssetTagging&) = default;
};
[[nodiscard]] std::vector<std::string> accepted_asset_tags(const AssetTagging&);
}  // namespace vecto::application
