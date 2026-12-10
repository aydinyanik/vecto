#pragma once
// Subject segmentation for Refine Matte Scribbles. With the optional model
// installed, SAM 2.1 Small (ONNX Runtime, CPU) segments the object the strokes
// point at; otherwise a GrabCut-style graph cut segments by color. The result is
// a coarse matte that Refine Matte refines in a band around its outline.
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace vecto::application {
struct MatteSegmentationInput final {
  int width{}, height{};               // At most kMatteSegmentationExtent on the long side.
  std::span<const std::uint8_t> rgb;   // Interleaved sRGB bytes, transparent areas black.
  std::span<const std::uint8_t> keep;  // Keep and Remove coverage bytes, one per pixel.
  std::span<const std::uint8_t> remove;
};
struct MatteSegmentation final {
  std::vector<float> mask;  // Foreground probability per input pixel; strokes are applied.
  bool ai{};                // False when the graph cut produced the mask.
};

inline constexpr int kMatteSegmentationExtent = 1024;

// The installed model: `runtime` is the ONNX Runtime library and `model` the folder
// holding vision_encoder.onnx and prompt_encoder_mask_decoder.onnx with their
// .onnx_data files.
// Empty paths fall back to the graph cut. Thread-safe.
void configure_matte_segmentation_model(std::filesystem::path runtime, std::filesystem::path model);
// Increments whenever the configured model changes, so cached masks can be renewed.
[[nodiscard]] std::uint64_t matte_segmentation_generation();
[[nodiscard]] bool matte_segmentation_model_configured();

// Thread-safe and blocking. The encoder's image embedding is cached by pixel
// content, so new strokes on an unchanged image only rerun the fast decoder.
// Errors in the optional model fall back to the graph cut.
[[nodiscard]] MatteSegmentation segment_matte(const MatteSegmentationInput&);

// Interactive prompts for Pixel Select's Object mode and Select Subject: points
// that include or exclude, and an optional box, in input pixels.
struct MattePromptPoint final {
  float x{}, y{};
  bool positive{true};
};
struct MattePromptInput final {
  int width{}, height{};              // At most kMatteSegmentationExtent on the long side.
  std::span<const std::uint8_t> rgb;  // Interleaved sRGB bytes, transparent areas black.
  std::span<const MattePromptPoint> points;
  std::optional<std::array<float, 4>> box;  // Left, top, right, bottom.
  bool ai_disabled{};  // Forces the graph cut, for tests and comparisons.
  // A single click is ambiguous (a shirt or the person wearing it): take the
  // largest of SAM's confident proposals, the whole object, as Photoshop does.
  bool whole{};
};
// Signed coverage on a grid stretched over the whole input: inside where > 0.
// Sample it bilinearly; the zero crossing is the outline.
struct MattePromptMask final {
  int width{}, height{};
  std::vector<float> logits;
  float score{};  // The model's predicted IoU; 1 for the graph cut.
  bool ai{};      // False when the graph cut produced the mask.
};
// Thread-safe and blocking; reuses the cached image embedding, so a new prompt
// on an unchanged image only reruns the decoder. Empty without a positive
// point or a box. Without the model, or when it fails, a graph cut answers.
[[nodiscard]] MattePromptMask segment_matte_prompts(const MattePromptInput&);
} // namespace vecto::application
