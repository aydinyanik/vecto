#pragma once
#include "lens_flare_look_builders.hpp"

#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

// Builders behind the built-in looks and presets. A real lens is imperfect in ways a
// default element is not, so every builder starts from believable optics: ghosts come
// in small uneven clusters and share one aperture, their bodies are faint with a soft
// rim brighter on one side, rays differ in length and width, arcs feather out instead
// of ending, and most of the light is in a soft bloom and a low veil rather than in
// outlines. A look states what is particular to its lens and overrides the rest on the
// element a builder returns. Lengths are tuned for a 1920x1080 artboard.
namespace vecto::core::lens_flare_build {
using ColorStops = std::initializer_list<std::pair<double, Color>>;

[[nodiscard]] constexpr Color rgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue) {
  return Color{red, green, blue, 255};
}

class LensKit final {
 public:
  // `ids` as the other builders: null draws fresh IDs. The returned element stays valid
  // until the next builder call.
  LensKit(LensFlareLookValues& look, StableIds* ids, std::int32_t seed);

  // The one aperture every ghost, orb and starburst of the lens uses (0 blades: round).
  void aperture(double blades, double roundness, double rotation = 0);
  void flicker(double amount, double speed, LensFlareFlickerStyle style = LensFlareFlickerStyle::smooth);
  // The Lens Surface a Dirt element reveals: a Library texture, or the generator.
  void surface_texture(LensFlareSurface surface);
  void surface_mix(double dust, double smudges, double fingerprints, double scratches, double density);

  // The light itself: a hot core inside a soft bloom.
  LensFlareElement& bloom(std::string name, double amount, double core, double radius, double halo, double falloff,
                          Color color);
  // Veiling glare: a very wide, weak wash that the lens surface breaks up.
  LensFlareElement& veil(std::string name, double amount, double radius, Color color, double aspect = 1,
                         double angle = 0);
  LensFlareElement& line(std::string name, double amount, double length, double thickness, Color color,
                         double angle = 0);
  LensFlareElement& spikes(std::string name, double amount, std::int32_t count, double length, double thickness,
                           Color color, double angle = 0);
  LensFlareElement& burst(std::string name, double amount, std::int32_t rays, double length, double thickness,
                          Color color);
  LensFlareElement& glint(std::string name, double amount, std::int32_t points, double length, double thickness,
                          Color color, double angle = 0);
  LensFlareElement& sparkle(std::string name, double amount, std::int32_t count, double radius, double length,
                            Color color);
  LensFlareElement& shimmer(std::string name, double amount, std::int32_t rays, double length, Color color);
  // A short run of ghosts between two axis positions; use several uneven runs, not one.
  LensFlareElement& ghosts(std::string name, double amount, std::int32_t count, double from, double to, double small,
                           double large, ColorStops coating);
  // One ghost at an axis position.
  LensFlareElement& ghost(std::string name, double amount, double axis, double radius, Color color);
  LensFlareElement& ring(std::string name, double amount, double axis, double radius, double width, Color color);
  // A feathered arc on the Lens Center facing the light, `half_angle` degrees each way.
  LensFlareElement& arc(std::string name, double amount, double radius, double half_angle, double width, Color color);
  LensFlareElement& caustic(std::string name, double amount, double axis, double radius, std::int32_t folds,
                            double depth, Color color);
  LensFlareElement& textured(std::string name, double amount, std::string_view texture, double axis, double radius,
                             Color color);
  LensFlareElement& orbs(std::string name, double amount, std::int32_t count, double small, double large,
                         double scatter, Color color);
  LensFlareElement& fan(std::string name, double amount, double length, double spread, Color color);
  // A cratered body at the light, which then stands in for the light's disc.
  LensFlareElement& moon(std::string name, double amount, double radius, double phase, Color color);
  // Reflections of the frame's own highlights, with the element's own defaults.
  LensFlareElement& image_ghost(std::string name, double amount);
  LensFlareElement& dirt(std::string name, double amount, double reveal, Color tint);

  // A built-in optical texture inside a ghost's aperture shape.
  void fill_with(LensFlareElement& ghost, std::string_view texture);
  // Colour along the element (along a ray from the light to its tip, over a glow's radius).
  void ramp(LensFlareElement& element, ColorStops stops);

 private:
  LensFlareElement& add(LensFlareElement element);
  void respond(LensFlareElement& element, Response response);
  void soften_ghost(LensFlareElement& element);
  void streak_ring(LensFlareElement& element, double radius, double width);
  std::int32_t next_seed();

  LensFlareLookValues& look_;
  StableIds* ids_;
  std::int32_t seed_;
};
} // namespace vecto::core::lens_flare_build
