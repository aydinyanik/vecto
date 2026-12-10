#pragma once

namespace vecto::renderer {

// Output Anti-aliasing (OUTPUT-005). Artwork paints and clips drawn on this thread
// use hard pixel coverage while an output frame with Anti-aliasing Off is drawing.
// Editor chrome keeps its own smooth paints and never reads this.
namespace detail {
inline thread_local bool artwork_antialias_enabled = true;
}  // namespace detail

[[nodiscard]] inline bool artwork_antialias() noexcept {
  return detail::artwork_antialias_enabled;
}

// Installs the frame's setting for one draw and restores the outer one, so nested
// filter and mask scenes keep the setting of the frame that contains them.
class ScopedArtworkAntialias final {
 public:
  explicit ScopedArtworkAntialias(bool enabled) noexcept : previous_(detail::artwork_antialias_enabled) {
    detail::artwork_antialias_enabled = enabled;
  }
  ~ScopedArtworkAntialias() { detail::artwork_antialias_enabled = previous_; }
  ScopedArtworkAntialias(const ScopedArtworkAntialias&) = delete;
  ScopedArtworkAntialias& operator=(const ScopedArtworkAntialias&) = delete;

 private:
  bool previous_;
};

}  // namespace vecto::renderer
