#include "vecto/core/rain_drops.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
#define VECTO_RAIN_DROPS_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX, STEP, FIELD, NEUTRAL) \
  RainDropsProperty{"rain_drops." #MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, STEP, FIELD, NEUTRAL, \
      &RainDropsSettings::MEMBER, &RainDropsPatch::MEMBER},
#define VECTO_RAIN_DROPS_SIMULATION_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX, STEP) \
  RainDropsProperty{"rain_drops." #MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, STEP, false, DEFAULT, \
      &RainDropsSettings::MEMBER, &RainDropsPatch::MEMBER},
constexpr std::array properties{
    VECTO_RAIN_DROPS_PROPERTIES(VECTO_RAIN_DROPS_DESCRIPTOR)
    VECTO_RAIN_DROPS_SIMULATION_PROPERTIES(VECTO_RAIN_DROPS_SIMULATION_DESCRIPTOR)};
#undef VECTO_RAIN_DROPS_SIMULATION_DESCRIPTOR
#undef VECTO_RAIN_DROPS_DESCRIPTOR

#define VECTO_RAIN_DROPS_INT_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL) \
  RainDropsInteger{"rain_drops." #MEMBER, LABEL, LOW, HIGH, DEFAULT, \
      &RainDropsSettings::MEMBER, &RainDropsPatch::MEMBER},
constexpr std::array integers{VECTO_RAIN_DROPS_INTEGERS(VECTO_RAIN_DROPS_INT_DESCRIPTOR)};
#undef VECTO_RAIN_DROPS_INT_DESCRIPTOR
} // namespace

std::span<const RainDropsProperty> rain_drops_properties() noexcept {
  return properties;
}

std::span<const RainDropsInteger> rain_drops_integers() noexcept {
  return integers;
}

const RainDropsProperty* find_rain_drops_property(std::string_view id) noexcept {
  const auto found = std::ranges::find(properties, id, &RainDropsProperty::id);
  return found == properties.end() ? nullptr : &*found;
}

const RainDropsInteger* find_rain_drops_integer(std::string_view id) noexcept {
  const auto found = std::ranges::find(integers, id, &RainDropsInteger::id);
  return found == integers.end() ? nullptr : &*found;
}

bool valid_rain_drops(const RainDropsSettings& value) noexcept {
  for (const auto& property : properties) {
    const double number = value.*property.member;
    if (!std::isfinite(number) || number < property.minimum || number > property.maximum) return false;
  }
  for (const auto& integer : integers) {
    const auto number = value.*integer.member;
    if (number < integer.minimum || number > integer.maximum) return false;
  }
  return true;
}

void apply_rain_drops_patch(RainDropsSettings& value, const RainDropsPatch& patch) {
  for (const auto& property : properties) {
    if (patch.*property.patch) value.*property.member = *(patch.*property.patch);
  }
  for (const auto& integer : integers) {
    if (patch.*integer.patch) value.*integer.member = *(patch.*integer.patch);
  }
}

RainDropsPatch rain_drops_preset(RainDropsPreset preset) noexcept {
  // Each preset writes the same weather values, so choosing one fully replaces the last.
  const auto weather = [](double amount, double size, double mist, double wind, double stickiness,
                          double wander, double attraction, double beads, double film, double condensation) {
    RainDropsPatch patch;
    patch.amount = amount;
    patch.drop_size = size;
    patch.mist = mist;
    patch.wind_strength = wind;
    patch.stickiness = stickiness;
    patch.wander = wander;
    patch.attraction = attraction;
    patch.trail_beads = beads;
    patch.film = film;
    patch.condensation = condensation;
    return patch;
  };
  switch (preset) {
    case RainDropsPreset::drizzle: return weather(14., 6., .3, 40., .6, .4, .65, .5, .2, .8);
    case RainDropsPreset::steady: return weather(22., 8., .35, 120., .5, .35, .6, .6, .3, .7);
    case RainDropsPreset::downpour: return weather(170., 10., .1, 200., .3, .25, .5, .6, .5, .2);
    case RainDropsPreset::side_wind: return weather(70., 8., .15, 1400., .4, .3, .55, .55, .4, .4);
    case RainDropsPreset::condensation: return weather(3., 7., .4, 0., .7, .4, .8, .7, .15, 1.);
  }
  return {};
}
} // namespace vecto::core
