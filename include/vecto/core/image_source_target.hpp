#pragma once
// Image Source as a data target (docs/features/data-sources.md 6.4). A Data Source cell names
// a file; the resolved file is written to a disposable evaluation copy of the image only, never
// to the authored locator. Image Fit decides how that file sits in the authored frame.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

struct ImageIntent;

// How an image chosen by a Data Source fills the object's authored frame. Fit shows the whole
// image, Fill covers the frame and crops the rest, Stretch ignores the image's proportions.
enum class ImageFit : std::uint8_t { fit, fill, stretch };
inline constexpr std::array<std::string_view, 3> kImageFitNames{"fit", "fill", "stretch"};
inline constexpr std::array<std::string_view, 3> kImageFitLabels{"Fit", "Fill", "Stretch"};

[[nodiscard]] constexpr std::string_view image_fit_name(ImageFit value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kImageFitNames.size() ? kImageFitNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<ImageFit> parse_image_fit(std::string_view text) noexcept {
  for (std::size_t i = 0; i < kImageFitNames.size(); ++i)
    if (text == kImageFitNames[i]) return static_cast<ImageFit>(i);
  return std::nullopt;
}

// A link and Field target only: the authored file changes through Relink, and it has no keys.
inline constexpr std::string_view kImageSource = "image.source";
// An authored mode with Step keys.
inline constexpr std::string_view kImageFit = "image.fit";

// Whether a Data Source can choose this object's image: a still image. Video, glTF and Gaussian
// Splat references and a Material's texture files keep their own source.
[[nodiscard]] bool image_source_target(const ImageIntent& image) noexcept;

}  // namespace vecto::core
