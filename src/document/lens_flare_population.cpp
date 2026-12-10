#include "lens_flare_population.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

// Population lights (LF-4a): one flare per published member of the Light Object.
// Every per-light value is seeded by the member's stable identity, so culling by Max
// Lights, Fast quality or a reordered population never reseeds a light.
namespace vecto::core {
namespace {
constexpr std::uint32_t kIntensityChannel = 0, kRotationChannel = 1, kSpacingChannel = 2;

std::uint64_t mix64(std::uint64_t value) noexcept {
  value += 0x9E3779B97F4A7C15ull;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31);
}

// Lights dim away from the Lens Center: none at the centre, (1 - falloff) at a frame
// corner, quadratic in between so the middle of the frame stays bright.
double center_gain(const EvaluatedLensFlare& flare, Point light, double falloff) noexcept {
  if (falloff <= 0) return 1;
  const double half_diagonal = .5 * std::hypot(flare.frame.width, flare.frame.height);
  if (half_diagonal <= 0) return 1;
  const double rho = std::min(1., std::hypot(light.x - flare.center.x, light.y - flare.center.y) / half_diagonal);
  return std::max(0., 1. - falloff * rho * rho);
}

// One light's values: the settings' light values with the member's opacity and scale,
// the per-light brightness jitter and the Center Falloff applied.
struct PopulationLight final {
  std::size_t member{};
  LensFlareLightValues values;
  Color color;
  double brightness{};
};

PopulationLight population_light(const EvaluatedLensFlare& flare, const LensFlareSettings& settings,
                                 const LensFlareMember& member, std::size_t index, const LensFlareLightValues& base) {
  PopulationLight light{index, base, settings.use_member_color ? member.color : settings.light_color, 0};
  auto& values = light.values;
  if (settings.use_member_opacity) values.strength *= std::clamp(member.opacity, 0., 1.);
  if (settings.use_member_size) values.size *= std::max(0., member.scale);
  const double jitter = lens_flare_light_jitter(member.identity, settings.variation_seed, kIntensityChannel);
  values.strength *= std::max(0., 1. + settings.vary_intensity * jitter);
  values.strength *= center_gain(flare, member.position, settings.center_falloff);
  light.brightness = values.strength * values.intensity;
  return light;
}

// The element with this light's rotation and ghost spacing jitter.
LensFlareElement varied_element(LensFlareElement element, double rotation, double spacing) {
  if (element.blades > 0 && element.blades < 3) element.blades = 3;
  element.rotation += rotation;
  element.axis_from *= spacing;
  element.axis_to *= spacing;
  element.axis *= spacing;
  return element;
}

bool glow_only(const LensFlareElement& element) noexcept {
  return element.kind == LensFlareElementKind::glow;
}

// Normalize: every kept light scales by 1 / sqrt(the kept lights' summed weight), a
// light's weight being its strength over the settings' own. Rendered at 10, 100 and 500
// lights, 1 / N keeps the total exact but the flares vanish, because the same energy is
// spread over the whole frame; the square root keeps them visible without washing out.
// A fading member changes the gain smoothly instead of popping, and a population worth
// one light or less is never boosted.
double normalize_gain(const std::vector<PopulationLight>& lights, const std::vector<bool>& keep,
                      const LensFlareLightValues& base) noexcept {
  if (base.strength <= 0) return 1;
  double weight = 0;
  for (const auto& light : lights)
    if (keep[light.member]) weight += light.values.strength / base.strength;
  return 1. / std::sqrt(std::max(1., weight));
}
} // namespace

double lens_flare_light_jitter(std::uint64_t identity, double seed, std::uint32_t channel) noexcept {
  const auto whole = std::uint64_t(std::max<long long>(0, std::llround(seed)));
  const auto hash = mix64(identity ^ mix64(whole * 0x632BE59BD9B4E019ull + channel));
  return double(hash >> 11) * (2. / 9007199254740992.) - 1.;
}

void layout_lens_flare_population(EvaluatedLensFlare& flare, const LensFlareSettings& settings,
                                  std::span<const LensFlareMember> members, double seconds) {
  layout_population_lights(flare, settings, members, seconds, true);
}

void layout_population_lights(EvaluatedLensFlare& flare, const LensFlareSettings& settings,
                              std::span<const LensFlareMember> members, double seconds, bool rank_lights) {
  flare.lights.clear();
  if (members.empty()) return;
  const auto base = lens_flare_light_values(settings, seconds);
  std::vector<PopulationLight> lights;
  lights.reserve(members.size());
  for (std::size_t i = 0; i < members.size(); ++i)
    lights.push_back(population_light(flare, settings, members[i], i, base));

  // The brightest lights first (ties in member order): Max Lights keeps the first ones,
  // Fast renders the first kLensFlareFastFullLights fully.
  std::vector<std::size_t> rank(lights.size());
  std::iota(rank.begin(), rank.end(), std::size_t{});
  std::ranges::stable_sort(rank, [&](std::size_t a, std::size_t b) {
    return lights[a].brightness > lights[b].brightness;
  });
  const auto kept = !rank_lights ? rank.size()
      : std::min(rank.size(), std::size_t(std::clamp(std::llround(settings.max_lights), 1ll, 1000ll)));
  std::vector<bool> keep(lights.size()), full(lights.size(), true);
  for (std::size_t r = 0; r < kept; ++r) {
    keep[rank[r]] = true;
    full[rank[r]] = !rank_lights || settings.quality == LensFlareQuality::exact || r < kLensFlareFastFullLights;
  }

  const double gain = settings.normalize && rank_lights ? normalize_gain(lights, keep, base) : 1.;

  // Lay the kept lights out in member order; the Lens Dirt (one lens surface) once.
  const Point anchor = flare.light;
  bool once_done = false;
  for (const auto& light : lights) {
    if (!keep[light.member]) continue;
    const auto& member = members[light.member];
    const auto index = std::uint32_t(flare.lights.size());
    LensFlareLight evaluated;
    evaluated.position = member.position;
    evaluated.color = light.color;
    evaluated.identity = member.identity;
    evaluated.brightness = light.brightness;
    evaluated.full = full[light.member];
    evaluated.occlusion.radius = lens_flare_occlusion_radius(light.values.source_size, light.values.size);
    flare.lights.push_back(evaluated);

    flare.light = member.position;
    auto values = light.values;
    const double rotation = settings.vary_rotation * 180. *
        lens_flare_light_jitter(member.identity, settings.variation_seed, kRotationChannel);
    const double spacing = 1. + .5 * settings.vary_spacing *
        lens_flare_light_jitter(member.identity, settings.variation_seed, kSpacingChannel);
    values.aperture_rotation += rotation;
    // The Lens Dirt is revealed by the radiance reaching it, which Normalize has already
    // lowered; its own strength stays, or it would dim twice.
    const auto dirt_values = values;
    values.strength *= gain;
    const auto first = flare.instances.size();
    append_lens_flare_disc(flare, values, lens_flare_hides_disc(settings.elements));
    for (const auto& element : settings.elements) {
      // The Lens Dirt and an Image Ghost belong to the lens, not to a light: once per flare, and
      // Normalize does not lower them.
      const bool once = element.kind == LensFlareElementKind::lens_dirt || element.kind == LensFlareElementKind::image_ghost;
      if (once) {
        if (once_done || !evaluated.full) continue;
      } else if (!evaluated.full && !glow_only(element)) {
        continue;
      }
      append_lens_flare_member(flare, settings, varied_element(element, rotation, spacing), once ? dirt_values : values);
    }
    for (auto i = first; i < flare.instances.size(); ++i) {
      flare.instances[i].light = index;
      once_done = once_done || flare.instances[i].kind == LensFlareInstanceKind::dirt ||
          flare.instances[i].kind == LensFlareInstanceKind::image_ghost;
    }
  }
  flare.light = anchor;
}
} // namespace vecto::core
