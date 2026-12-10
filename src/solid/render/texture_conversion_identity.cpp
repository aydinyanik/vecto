#include "texture_conversion_identity.hpp"
namespace vecto::solid {
TextureConversionIdentity::TextureConversionIdentity(const std::shared_ptr<const CanvasTexture>& source)
    : source_(source) {}
bool TextureConversionIdentity::matches(const std::shared_ptr<const CanvasTexture>& source) const noexcept {
  return source_.lock()==source;
}
bool TextureConversionIdentity::expired() const noexcept { return source_.expired(); }
}
