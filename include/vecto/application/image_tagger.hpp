#pragma once

#include "vecto/application/asset_tagging.hpp"
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>

namespace vecto::application {
struct ImageTaggerSpec final {
  std::filesystem::path runtime;
  std::filesystem::path model;
  std::string input;
  std::string output;
  int side{224};
  int dimension{};
  std::vector<std::string> labels;
  // Empty for a classifier; otherwise row-major, unit-length text embeddings.
  std::vector<float> embeddings;
  // Optional per-label sigmoid calibration of raw scores: 1 / (1 + exp(-(scale * raw + bias))).
  bool calibrated{};
  float logit_scale{1}, logit_bias{};
  // Suggestions keep the best label plus others scoring at least `threshold`, up to `max_tags`.
  float threshold{-std::numeric_limits<float>::infinity()};
  int max_tags{3};
  // Embedding mode: skip a label whose text-embedding cosine with a kept label exceeds this.
  float max_tag_similarity{std::numeric_limits<float>::infinity()};
  // Calibrated models: also keep labels whose logit is within this gap of the best label's.
  std::optional<float> max_logit_gap;
};

// Optional ONNX Runtime C-ABI adapter. It owns no UI, document or image types.
// Construct/run on the shared worker budget; a session uses one CPU thread.
class ImageTagger final {
 public:
  explicit ImageTagger(ImageTaggerSpec);
  ~ImageTagger();
  ImageTagger(const ImageTagger&) = delete;
  ImageTagger& operator=(const ImageTagger&) = delete;
  [[nodiscard]] std::vector<AssetTagScore> predict(std::span<const float> rgb_nchw,
                                                 std::stop_token = {});
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::application
