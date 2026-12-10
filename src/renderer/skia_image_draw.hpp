#pragma once
#include "include/core/SkRefCnt.h"
#include <memory>
class SkImage;
namespace vecto::core { struct ImagePixels; }
namespace vecto::renderer::detail {
struct ImageSamplingState;
// Nested processing scenes inherit the root viewport/output sampling policy.
class ImageSamplingScope final {
 public:
  explicit ImageSamplingScope(bool preview_images);
  ~ImageSamplingScope();
  ImageSamplingScope(const ImageSamplingScope&) = delete;
  ImageSamplingScope& operator=(const ImageSamplingScope&) = delete;
 private:
  ImageSamplingState* state_{};
};
[[nodiscard]] bool image_previews_allowed();
// Stable zero-copy source identity lets Ganesh retain its texture across edits.
[[nodiscard]] sk_sp<SkImage> field_source_image(const std::shared_ptr<const core::ImagePixels>&);
}
