#pragma once

#include <array>
#include <memory>
#include <span>
#include <string>

namespace vecto::color {

enum class Direction { srgb_to_working, working_to_srgb };

// Adapter values only, not authoritative document objects. Pixels are straight
// RGBA unless the caller explicitly selects premultiplied processing.
using Pixel = std::array<float, 4>;

class Processor final {
 public:
  explicit Processor(Direction direction);
  ~Processor();
  Processor(Processor&&) noexcept;
  Processor& operator=(Processor&&) noexcept;
  Processor(const Processor&) = delete;
  Processor& operator=(const Processor&) = delete;

  // Rejects nonfinite input/invalid coverage before changing any pixels.
  void apply(std::span<Pixel> pixels, bool premultiplied = false) const;
  [[nodiscard]] const std::string& cache_id() const noexcept;
  // OCIO-extracted GLSL, restricted to the bundled, resource-free processor.
  [[nodiscard]] const std::string& gpu_shader() const noexcept;
  [[nodiscard]] static std::string config_identity();

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::color
