#include "vecto/core/composition_time.hpp"
#include "vecto/core/speed_integral.hpp"
#include "vecto/core/document_intents.hpp"
#include <limits>
namespace vecto::core {
double composition_elapsed_seconds(const Document& document, const Uuid& owner,
    double in_seconds, double parent_seconds, double base_speed) {
  const AnimationTrack* speed{};
  for (const auto& track : document.raw_only_animation_tracks())
    if (track.owner == owner && track.property == "composition.speed" && track.enabled && !track.keys.empty()) { speed = &track; break; }
  if (!speed) return (parent_seconds - in_seconds) * base_speed;
  const auto* board = document.owning_artboard(owner);
  if (!board) return std::numeric_limits<double>::quiet_NaN();
  const double fps = document.timeline(board->id).fps;
  return speed_track_integral(*speed, in_seconds * fps, parent_seconds * fps, base_speed, .001, 1000.) / fps;
}
} // namespace vecto::core
