#pragma once
#include <memory>
namespace vecto::solid {
struct CanvasTexture;
// A conversion follows the immutable texture (capture revision + slot mode), not
// a backend scene generation. Cache entries must not prolong that source's life.
class TextureConversionIdentity final {
 public:
  TextureConversionIdentity() = default;
  explicit TextureConversionIdentity(const std::shared_ptr<const CanvasTexture>&);
  [[nodiscard]] bool matches(const std::shared_ptr<const CanvasTexture>&) const noexcept;
  [[nodiscard]] bool expired() const noexcept;
 private:
  std::weak_ptr<const CanvasTexture> source_;
};
}
