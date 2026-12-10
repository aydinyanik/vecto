#pragma once
// Render-worker environment maps: decodes a frame's environment source (a bundled
// preset or an Image source's bytes) into the rendering space once and keeps the few
// most recent maps, so switching sources or scrubbing exposure never re-decodes.
#include "solid_frame_input.hpp"
#include <cstddef>
#include <list>
#include <stop_token>
#include <string>

namespace vecto::solid {
class EnvironmentCache {
public:
  // Sets `input.environment` from `input.environment_source` (left alone without a
  // source). A source that cannot be decoded leaves no map (no environment light: the
  // scene cache never substitutes the neutral sky for an authored source) and sets
  // error() until another source is chosen; a decoded source clears it. Worker only.
  void resolve(SolidFrameInput& input, std::stop_token stop = {});
  [[nodiscard]] const std::string& error() const noexcept { return error_; }
  static constexpr std::size_t capacity = 4;
private:
  struct Entry {
    core::EnvironmentSource kind{};
    const core::ImageOriginal* image{}; // Identity of an Image source's bytes (kept alive below).
    std::shared_ptr<const core::ImageOriginal> retained;
    core::RenderingSpace space{};
    std::shared_ptr<const EnvironmentMap> map;
    std::string error; // A failed decode is remembered, not retried every frame.
  };
  std::list<Entry> entries_;
  std::string error_;
};
}
