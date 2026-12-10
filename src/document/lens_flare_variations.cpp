#include "vecto/core/lens_flare.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

// Variations: a seeded take of a look (LF-2a; LF-2c varies from the reference look's
// own values so repeated takes never drift). Only Look macros and element values
// change; element IDs stay, so their tracks stay attached.
namespace vecto::core {
namespace {
class Dice final {
 public:
  Dice(std::uint32_t seed, std::uint32_t stream) noexcept
      : state_(seed * 0x9E3779B97F4A7C15ull + stream * 0xBF58476D1CE4E5B9ull + 1) {}
  // Uniform in [low, high).
  double operator()(double low, double high) noexcept { return low + (high - low) * next(); }
  std::int32_t step(std::int32_t low, std::int32_t high) noexcept {
    return low + std::int32_t(next() * double(high - low + 1));
  }

 private:
  double next() noexcept {
    state_ += 0x9E3779B97F4A7C15ull;
    auto z = state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return double(z >> 11) / 9007199254740992.;
  }
  std::uint64_t state_;
};

// Rotates a colour's hue by `degrees` around the grey axis, keeping its luminance.
Color rotate_hue(const Color& color, double degrees) noexcept {
  const double angle = degrees * std::numbers::pi / 180.;
  const double c = std::cos(angle);
  const double s = std::sin(angle);
  const double y = .299 * color.red + .587 * color.green + .114 * color.blue;
  const double i = .596 * color.red - .274 * color.green - .322 * color.blue;
  const double q = .211 * color.red - .523 * color.green + .312 * color.blue;
  const double i2 = i * c - q * s;
  const double q2 = i * s + q * c;
  const auto channel = [](double value) { return std::clamp(value, 0., 255.); };
  return Color{channel(y + .956 * i2 + .621 * q2), channel(y - .272 * i2 - .647 * q2),
               channel(y - 1.106 * i2 + 1.703 * q2), color.alpha};
}

// Scales or shifts one element value inside its table range. Factors are drawn
// symmetrically around 1 and offsets around 0, so takes scatter around the base
// instead of trending.
void clamp_member(LensFlareElement& element, double LensFlareElement::*member, double value) {
  for (const auto& property : lens_flare_element_properties())
    if (property.member == member) element.*member = std::clamp(value, property.minimum, property.maximum);
}
void scale(LensFlareElement& element, double LensFlareElement::*member, Dice& dice, double spread) {
  clamp_member(element, member, element.*member * (1. + dice(-spread, spread)));
}
void shift(LensFlareElement& element, double LensFlareElement::*member, Dice& dice, double spread) {
  clamp_member(element, member, element.*member + dice(-spread, spread));
}
void nudge(LensFlareElement& element, std::int32_t LensFlareElement::*member, std::int32_t offset) {
  for (const auto& property : lens_flare_element_integers())
    if (property.member == member)
      element.*member = std::clamp(element.*member + offset, property.minimum, property.maximum);
}

bool applies(const LensFlareElement& element, std::string_view field) {
  for (const auto& property : lens_flare_element_properties())
    if (property.field == field) return lens_flare_family_applies(property.family, element.kind);
  for (const auto& property : lens_flare_element_integers())
    if (property.field == field) return lens_flare_family_applies(property.family, element.kind);
  return false;
}

// Character first: colour, spacing, counts, rotations, chromatic spread and radii
// move more than the element's overall brightness and size.
void vary_element(LensFlareElement& e, Dice& dice) {
  using K = LensFlareElementKind;
  using E = LensFlareElement;
  scale(e, &E::amount, dice, .2);
  if (applies(e, "core_radius")) scale(e, &E::core_radius, dice, .12);
  if (e.kind == K::glow) scale(e, &E::halo_radius, dice, .12);
  if (applies(e, "length")) scale(e, &E::length, dice, .18);
  if (applies(e, "axis")) shift(e, &E::axis, dice, .2);
  if (applies(e, "radius")) scale(e, &E::radius, dice, .3);
  if (applies(e, "ring_width")) scale(e, &E::ring_width, dice, .3);
  if (applies(e, "chromatic_spread")) scale(e, &E::chromatic_spread, dice, .4);
  if (e.kind == K::ghost_chain) {
    // Spacing: where the chain starts and ends along the axis, and its sizes.
    shift(e, &E::axis_from, dice, .15);
    shift(e, &E::axis_to, dice, .3);
    scale(e, &E::size_from, dice, .25);
    scale(e, &E::size_to, dice, .25);
    nudge(e, &E::count, dice.step(-2, 2));
  }
  if (e.kind == K::multi_streak || e.kind == K::sparkle) nudge(e, &E::count, dice.step(-2, 2));
  if (e.kind == K::multi_streak || e.kind == K::sparkle) shift(e, &E::angle, dice, 20.);
  if (e.kind == K::hoop) {
    shift(e, &E::arc_start, dice, 12.);
    shift(e, &E::arc_end, dice, 12.);
  }
  if (applies(e, "rays")) nudge(e, &E::rays, dice.step(-16, 16));
  if (applies(e, "rotation") && !e.use_aperture) shift(e, &E::rotation, dice, 25.);
  if (e.kind == K::caustic) {
    shift(e, &E::depth, dice, .1);
    nudge(e, &E::folds, dice.step(-1, 1));
  }
  // Streak, Ring and Hoop draw their seed last, only where it shows, so earlier takes keep theirs.
  if (applies(e, "seed") && e.kind != K::streak && e.kind != K::ring && e.kind != K::hoop)
    e.seed = std::int32_t(dice(0, 100000));
  // A hue turn keeps the palette's relations while changing its mood.
  const double hue = dice(-30, 30);
  if (e.kind != K::lens_dirt) e.color = rotate_hue(e.color, hue);
  for (auto& stop : e.ramp) stop.color = rotate_hue(stop.color, hue + dice(-10, 10));
  // LF-7 values vary only where an element uses them (drawn after every earlier value,
  // so earlier takes keep theirs): the cone turns, a hole, a rainbow or a streak's
  // offset moves a little, the orbs' sizes and a fan's spread change.
  if (applies(e, "cone_spread") && e.cone_spread < 360.) {
    shift(e, &E::cone_direction, dice, 20.);
    scale(e, &E::cone_spread, dice, .2);
  }
  if (applies(e, "inner_radius") && e.inner_radius > 0) scale(e, &E::inner_radius, dice, .2);
  if (applies(e, "rainbow") && e.rainbow != 0) scale(e, &E::rainbow, dice, .25);
  if (applies(e, "offset") && e.offset != 0) scale(e, &E::offset, dice, .25);
  if (applies(e, "complexity") && e.complexity > 0) shift(e, &E::evolution, dice, 180.);
  if (applies(e, "break_up") && e.break_up > 0) {
    scale(e, &E::break_size, dice, .3);
    if (e.kind == K::streak) e.seed = std::int32_t(dice(0, 100000));
  }
  if (applies(e, "streaks") && e.streaks > 0) {
    scale(e, &E::streak_length, dice, .3);
    e.seed = std::int32_t(dice(0, 100000));
  }
  if (e.kind == K::lens_orbs) {
    nudge(e, &E::count, dice.step(-3, 3));
    scale(e, &E::size_from, dice, .25);
    scale(e, &E::size_to, dice, .25);
  }
}

// The reference look's values on the settings' element identities: IDs, names,
// enable states, groups and response curves stay; ramp stops keep their IDs when
// the stop count is unchanged.
std::vector<LensFlareElement> reference_elements(const LensFlareSettings& settings, const LensFlareLookValues& look) {
  auto elements = look.elements;
  for (std::size_t i = 0; i < elements.size(); ++i) {
    const auto& current = settings.elements[i];
    auto& element = elements[i];
    element.id = current.id;
    element.name = current.name;
    element.enabled = current.enabled;
    element.group = current.group;
    for (const auto& curve : lens_flare_curves()) element.*curve.member = current.*curve.member;
    if (element.ramp.size() == current.ramp.size())
      for (std::size_t s = 0; s < element.ramp.size(); ++s) element.ramp[s].id = current.ramp[s].id;
    else
      element.ramp = current.ramp;
  }
  return elements;
}
} // namespace

LensFlareLookValues vary_lens_flare_look(const LensFlareSettings& settings, std::uint32_t seed) {
  // The base: the reference look's own values, else the given values.
  LensFlareSettings base = settings;
  if (const auto reference = reference_lens_flare_look(settings)) {
    const auto look = lens_flare_look(*reference);
    apply_lens_flare_patch(base, look.look);
    base.elements = reference_elements(settings, look);
  }
  LensFlareLookValues values;
  Dice look(seed, 0);
  const auto macro = [&](std::string_view id, double value) {
    const auto* property = find_lens_flare_property(id);
    return std::clamp(value, property->minimum, property->maximum);
  };
  // Size and Intensity stay in a narrow band; Ghosts and Chromatic vary more.
  values.look.intensity = macro("lens_flare.intensity", base.intensity * (1. + look(-.08, .08)));
  values.look.size = macro("lens_flare.size", base.size * (1. + look(-.08, .08)));
  values.look.anamorphic = macro("lens_flare.anamorphic", base.anamorphic > 0 ? base.anamorphic + look(-.12, .12) : 0.);
  values.look.ghosts = macro("lens_flare.ghosts", base.ghosts * (1. + look(-.2, .2)));
  values.look.chromatic = macro("lens_flare.chromatic", base.chromatic * (1. + look(-.35, .35)));
  values.elements = base.elements;
  for (std::size_t i = 0; i < values.elements.size(); ++i) {
    Dice dice(seed, std::uint32_t(i + 1));
    vary_element(values.elements[i], dice);
  }
  return values;
}
} // namespace vecto::core
