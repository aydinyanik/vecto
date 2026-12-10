#include "vecto/application/color_mixer.hpp"

#include "vecto/core/color_animation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

// Generated mixers (docs/features/color-mixer.md section 6): a preset is data,
// painted by the mixer's own brushes so it fits the strip at any size and
// reproduces exactly for a seed.
namespace vecto::application {
namespace {
struct Lch {
  double l{}, c{}, h{};
};
struct Offset {
  double dl{}, dc{}, dh{};
  // Degrees toward warm light (h 85) when positive, toward cool shade (h 265)
  // when negative, so one band shifts every hue of a wide palette the same way.
  double dw{};
};
struct Preset {
  Preset() = default;
  Preset(std::string name_, std::vector<Lch> progression_, std::vector<Offset> cross_, std::vector<Lch> accents_,
         int columns_ = 16)
      : name(std::move(name_)), progression(std::move(progression_)), cross(std::move(cross_)),
        accents(std::move(accents_)), columns(columns_) {}
  std::string name;
  std::vector<Lch> progression;  // left to right
  std::vector<Offset> cross;     // top to bottom bands
  std::vector<Lch> accents;
  int columns{16};                // clean patches along the strip; wide palettes need more
  std::vector<double> positions;  // of the progression stops; empty spaces them evenly
};

// OKLCH ranges from the spec table: L 0..1, chroma, hue in degrees.
const std::vector<Preset>& presets() {
  // Light and shade bands shared by the wide palettes: highlight, light, local
  // color, shadow and deep shadow, warm in the light and cool in the shade.
  static const std::vector<Offset> kLightToShade{
      {.20, -.04, 0, 12}, {.10, -.015, 0, 6}, {}, {-.15, .005, 0, -10}, {-.28, -.025, 0, -18}};
  static const std::vector<Preset> table{
      {"Skin Tones",
       {{.92, .035, 65}, {.84, .055, 60}, {.74, .075, 55}, {.64, .09, 50}, {.52, .09, 45}, {.40, .075, 42}, {.28, .06, 38}},
       {{0, .005, -10}, {}, {-.01, -.012, 15}},
       {{.70, .12, 20}, {.50, .13, 30}, {.70, .02, 240}}},
      {"Hair",
       {{.90, .03, 90}, {.78, .09, 80}, {.66, .11, 70}, {.48, .12, 40}, {.38, .06, 55}, {.25, .035, 50}, {.16, .02, 260}},
       {{0, -.03, 0}, {}, {0, .025, -5}},
       {{.65, .005, 250}, {.95, .02, 90}}},
      {"Natural Greens",
       {{.88, .16, 120}, {.76, .17, 128}, {.64, .15, 136}, {.52, .12, 142}, {.42, .09, 150}, {.32, .07, 165}},
       {{0, .02, 0}, {}, {0, -.08, -10}},
       {{.72, .11, 85}, {.38, .05, 55}, {.80, .04, 200}}},
      {"Day Sky",
       {{.50, .14, 258}, {.60, .12, 252}, {.70, .09, 245}, {.80, .06, 235}, {.88, .04, 225}, {.93, .025, 215}},
       {{}, {.03, -.03, 0}, {0, -.08, 0}},
       {{.96, .015, 85}, {.72, .03, 270}}},
      {"Sunset & Golden Hour",
       {{.32, .12, 290}, {.45, .14, 320}, {.62, .15, 360}, {.70, .15, 35}, {.78, .16, 55}, {.86, .14, 80}, {.93, .08, 95}},
       {{.04, 0, 8}, {}, {-.12, -.06, 25}},
       {{.98, .04, 95}, {.15, .03, 280}}},
      {"Night",
       {{.12, .04, 270}, {.18, .05, 265}, {.24, .06, 258}, {.30, .06, 250}, {.35, .05, 240}},
       {{.12, -.01, -15}, {}, {-.05, 0, 0}},
       {{.70, .15, 60}, {.85, .12, 85}}},
      {"Earth & Stone",
       {{.85, .06, 80}, {.72, .11, 75}, {.55, .12, 45}, {.40, .06, 55}, {.30, .04, 50}},
       {{0, .01, 0}, {}, {-.03, -.05, 180}},
       {{.55, .06, 130}, {.18, .02, 60}}},
      {"Water",
       {{.75, .10, 190}, {.65, .10, 200}, {.55, .10, 215}, {.42, .09, 235}, {.30, .08, 250}, {.25, .07, 255}},
       {{0, .01, 0}, {}, {0, -.05, -40}},
       {{.96, .01, 200}, {.80, .05, 230}}},
      {"Fire & Light",
       {{.97, .06, 100}, {.88, .15, 85}, {.76, .17, 60}, {.64, .19, 40}, {.52, .17, 30}, {.30, .02, 50}},
       {{.04, 0, 0}, {}, {-.08, .02, 0}},
       {{.55, .15, 260}, {.60, .005, 60}}},
      {"Metals",
       {{.90, .10, 90}, {.75, .12, 80}, {.50, .08, 70}, {.92, .005, 250}, {.70, .008, 250}, {.40, .01, 250},
        {.70, .11, 45}, {.42, .08, 40}, {.60, .07, 65}, {.35, .05, 60}},
       {{.05, .01, 0}, {}, {-.03, -.02, 0}},
       {{.60, .06, 240}, {.80, .08, 70}}},
      {"Flowers",
       {{.62, .18, 10}, {.58, .22, 340}, {.50, .18, 300}, {.88, .17, 95}, {.72, .15, 35}, {.80, .09, 355}},
       {{.08, -.03, 0}, {}, {-.12, 0, -15}},
       {{.55, .12, 140}, {.40, .09, 150}, {.60, .12, 80}}},
      {"Neutrals & Greys",
       {{.10, 0, 70}, {.30, 0, 70}, {.50, 0, 70}, {.70, 0, 70}, {.85, 0, 70}, {.95, 0, 70}},
       {{0, .015, 0}, {}, {0, .015, 180}},
       {{0, 0, 0}, {1, 0, 0}}},
      {"Painter's Spectrum",
       {{.58, .17, 25}, {.68, .16, 50}, {.78, .15, 80}, {.82, .15, 100}, {.74, .15, 125}, {.62, .14, 148},
        {.60, .10, 185}, {.60, .10, 220}, {.52, .14, 255}, {.48, .15, 290}, {.56, .17, 330}, {.56, .18, 10}},
       kLightToShade,
       {{.97, .01, 90}, {.16, .01, 270}},
       28},
      {"Muted Spectrum",
       {{.58, .07, 30}, {.66, .07, 60}, {.74, .07, 90}, {.68, .06, 125}, {.58, .06, 155}, {.58, .05, 195},
        {.56, .06, 235}, {.52, .06, 275}, {.54, .06, 315}, {.56, .07, 355}},
       kLightToShade,
       {{.94, .015, 85}, {.22, .015, 265}},
       24},
      {"Artist Pigments",
       {{.95, .02, 95}, {.88, .17, 100}, {.72, .12, 80}, {.70, .17, 55}, {.58, .20, 30}, {.42, .15, 10},
        {.50, .11, 45}, {.36, .05, 55}, {.48, .11, 135}, {.50, .10, 170}, {.64, .10, 225}, {.42, .18, 268},
        {.38, .15, 305}, {.32, .03, 250}},
       {{.24, -.06, 0, 8}, {.11, -.02, 0, 4}, {}, {-.14, .005, 0, -8}, {-.26, -.03, 0, -14}},
       {{.98, .005, 95}, {.14, .005, 260}},
       28},
      {"Portrait",
       {{.90, .04, 65}, {.80, .07, 58}, {.70, .085, 52}, {.58, .09, 46}, {.46, .08, 42}, {.34, .06, 38},
        {.56, .13, 18}, {.80, .09, 85}, {.48, .08, 55}, {.24, .03, 45}, {.55, .07, 230}, {.56, .07, 150},
        {.66, .02, 250}},
       {{.20, -.03, 0, 10}, {.10, -.01, 0, 5}, {}, {-.11, .01, 0, -6}, {-.20, -.01, 0, -12}},
       {{.68, .12, 20}, {.50, .13, 30}, {.97, .01, 85}},
       26},
      {"Landscape",
       {{.86, .05, 230}, {.70, .10, 245}, {.62, .06, 270}, {.56, .05, 200}, {.50, .09, 160}, {.60, .14, 140},
        {.76, .15, 118}, {.78, .12, 88}, {.62, .10, 60}, {.46, .07, 55}, {.62, .02, 70}, {.52, .08, 215}},
       kLightToShade,
       {{.96, .02, 85}, {.18, .02, 250}},
       24},
  };
  return table;
}

const Preset* find_preset(const std::string& name) {
  for (const auto& preset : presets())
    if (preset.name == name) return &preset;
  return nullptr;
}

// Deterministic generator for layouts (splitmix64).
class Random final {
 public:
  explicit Random(std::uint64_t seed) : state_(seed * 0x9E3779B97F4A7C15ULL + 0xD1B54A32D192ED03ULL) {}
  double next() noexcept {
    std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return double((z ^ (z >> 31)) >> 11) * 0x1.0p-53;
  }
  double between(double a, double b) noexcept { return a + (b - a) * next(); }
  std::uint64_t bits() noexcept { return static_cast<std::uint64_t>(next() * 0x1.0p53) + 1; }

 private:
  std::uint64_t state_;
};

// OKLCH to sRGB, reducing chroma until the color fits the sRGB gamut.
core::Color to_color(Lch value) {
  const auto in_gamut = [](const core::Color& c) {
    constexpr double e = 1e-4;
    return c.red >= -e && c.green >= -e && c.blue >= -e && c.red <= 1 + e && c.green <= 1 + e && c.blue <= 1 + e;
  };
  const double l = std::clamp(value.l, 0.0, 1.0);
  core::OklchColor lch{l, std::max(value.c, 0.0), core::wrap_color_hue(value.h), 1};
  auto rgb = core::animation_rgb(lch);
  if (!in_gamut(rgb)) {
    double low = 0, high = lch.chroma;
    for (int i = 0; i < 10; ++i) {
      lch.chroma = (low + high) / 2;
      (in_gamut(core::animation_rgb(lch)) ? low : high) = lch.chroma;
    }
    lch.chroma = low;
    rgb = core::animation_rgb(lch);
  }
  rgb.red = std::clamp(rgb.red, 0.0, 1.0);
  rgb.green = std::clamp(rgb.green, 0.0, 1.0);
  rgb.blue = std::clamp(rgb.blue, 0.0, 1.0);
  return core::color_in_space(rgb, core::ColorSpace::srgb);
}

Lch to_lch(core::Color color) {
  const auto value = core::animation_oklch(color);
  return {value.lightness, value.chroma, value.hue};
}

double lerp_hue(double from, double to, double t) {
  return from + core::color_hue_delta(from, to, core::ColorHueRoute::shortest) * t;
}

Lch toward_hue(Lch value, double target, double amount) {
  const double delta = core::color_hue_delta(value.h, target, core::ColorHueRoute::shortest);
  value.h += std::copysign(std::min(std::abs(delta), amount), delta);
  return value;
}

// The preset's color at normalized strip coordinates (u along, v across).
Lch field(const Preset& preset, double u, double v) {
  const auto& stops = preset.progression;
  Lch base = stops.front();
  if (stops.size() > 1) {
    const auto position = [&](std::size_t i) {
      return preset.positions.empty() ? double(i) / double(stops.size() - 1) : preset.positions[i];
    };
    u = std::clamp(u, position(0), position(stops.size() - 1));
    std::size_t i = 0;
    while (i + 2 < stops.size() && u > position(i + 1)) ++i;
    const double span = std::max(position(i + 1) - position(i), 1e-9);
    const double t = std::clamp((u - position(i)) / span, 0.0, 1.0);
    const auto& a = stops[i];
    const auto& b = stops[i + 1];
    // A near-neutral stop takes the other stop's hue, so greys do not swing through red.
    const double ha = a.c < .01 ? b.h : a.h, hb = b.c < .01 ? a.h : b.h;
    base = {std::lerp(a.l, b.l, t), std::lerp(a.c, b.c, t), lerp_hue(ha, hb, t)};
  }
  Offset offset;
  if (const auto& cross = preset.cross; !cross.empty()) {
    const double band = std::clamp(v * double(cross.size()) - .5, 0.0, double(cross.size() - 1));
    const auto i = std::min(static_cast<std::size_t>(band), cross.size() - 1);
    const auto j = std::min(i + 1, cross.size() - 1);
    const double t = band - double(i);
    offset = {std::lerp(cross[i].dl, cross[j].dl, t), std::lerp(cross[i].dc, cross[j].dc, t),
              std::lerp(cross[i].dh, cross[j].dh, t), std::lerp(cross[i].dw, cross[j].dw, t)};
  }
  Lch value{base.l + offset.dl, base.c + offset.dc, base.h + offset.dh};
  if (offset.dw != 0) value = toward_hue(value, offset.dw > 0 ? 85 : 265, std::abs(offset.dw));
  return value;
}

Lch jitter(Lch value, Random& random) {
  return {value.l + random.between(-.025, .025), value.c * random.between(.85, 1.15), value.h + random.between(-5, 5)};
}

// Paints a short slightly curved stroke from a to b.
void stroke(ColorMixer& mixer, ColorMixerStroke kind, core::Point a, core::Point b, double radius, core::Color color,
            Random& random) {
  constexpr int kSamples = 8;
  const double bend = random.between(-.12, .12);
  const core::Point normal{-(b.y - a.y), b.x - a.x};
  std::vector<ColorMixer::Sample> samples;
  for (int i = 0; i <= kSamples; ++i) {
    const double t = double(i) / kSamples;
    const double curve = std::sin(t * std::numbers::pi) * bend;
    const double pressure = kind == ColorMixerStroke::clean ? 1 : .75 + .25 * std::sin(t * std::numbers::pi);
    samples.push_back({{std::lerp(a.x, b.x, t) + normal.x * curve, std::lerp(a.y, b.y, t) + normal.y * curve},
                       pressure, .016 * i});
  }
  // Generated smears space their dabs wider than hand strokes: same look, a quarter of the work.
  mixer.paint_stroke(kind, samples, color, radius, random.bits(), kind == ColorMixerStroke::smear ? .1 : 0);
}

// Underpaint, patches of clean key colors, then a mixing pass that blends
// neighbors while leaving about a third of the area clean. Accents stay out of
// the strip (they read as stray blobs); they serve as Cel Shading bases.
ColorMixer paint_preset(const Preset& preset, std::uint64_t seed) {
  constexpr double W = kColorMixerWidth, H = kColorMixerHeight;
  Random random(seed);
  ColorMixer scratch;
  // The underpaint only shows between patches: a coarse field, bilinearly filled.
  constexpr int kStep = 8, kColumns = kColorMixerWidth / kStep + 1, kRows = kColorMixerHeight / kStep + 1;
  std::vector<core::Color> coarse;
  for (int j = 0; j < kRows; ++j)
    for (int i = 0; i < kColumns; ++i)
      coarse.push_back(core::color_in_space(to_color(field(preset, i * kStep / W, j * kStep / H)),
                                            core::ColorSpace::linear_srgb));
  scratch.fill_pixels([&](int x, int y) {
    const int i = std::min(x / kStep, kColumns - 2), j = std::min(y / kStep, kRows - 2);
    const double s = double(x - i * kStep) / kStep, t = double(y - j * kStep) / kStep;
    const auto at = [&](int a, int b) -> const core::Color& { return coarse[std::size_t(b * kColumns + a)]; };
    const auto mix = [&](double core::Color::*channel) {
      return std::lerp(std::lerp(at(i, j).*channel, at(i + 1, j).*channel, s),
                       std::lerp(at(i, j + 1).*channel, at(i + 1, j + 1).*channel, s), t);
    };
    return core::Color{mix(&core::Color::red), mix(&core::Color::green), mix(&core::Color::blue), 1,
                       core::ColorSpace::linear_srgb};
  });
  const int columns = preset.columns, rows = std::max<int>(2, static_cast<int>(preset.cross.size()));
  std::vector<int> order(std::size_t(columns * rows));
  std::iota(order.begin(), order.end(), 0);
  for (std::size_t i = order.size(); i > 1; --i)
    std::swap(order[i - 1], order[static_cast<std::size_t>(random.next() * double(i))]);
  for (const int cell : order) {
    const double u = (cell % columns + .5 + random.between(-.3, .3)) / columns;
    const double v = (cell / columns + .5 + random.between(-.25, .25)) / rows;
    const double length = W / columns * random.between(.7, 1.3), angle = random.between(-.35, .35);
    const core::Point center{u * W, v * H}, half{std::cos(angle) * length / 2, std::sin(angle) * length / 2};
    stroke(scratch, ColorMixerStroke::clean, {center.x - half.x, center.y - half.y}, {center.x + half.x, center.y + half.y},
           H / rows * random.between(.45, .65), to_color(jitter(field(preset, u, v), random)), random);
  }
  for (int i = 0; i < 10; ++i) {
    const core::Point at{random.between(0, 1) * W, random.between(.15, .85) * H};
    const double length = W * random.between(.06, .13), angle = random.between(-.5, .5);
    stroke(scratch, ColorMixerStroke::smear, at, {at.x + std::cos(angle) * length, at.y + std::sin(angle) * length},
           H * random.between(.16, .26), {}, random);
  }
  return scratch;
}

void replace_paint(ColorMixer& mixer, const ColorMixer& generated, ColorMixerOrigin origin) {
  mixer.checkpoint();
  mixer.set_paint(generated.paint());
  mixer.origin = std::move(origin);
}

Preset palette_preset(const std::vector<ColorMixerSwatch>& palette) {
  Preset preset;
  double total = 0;
  for (const auto& swatch : palette) total += std::max(swatch.weight, 0.0);
  // Each color gets its share of the width, but at least 4% so rare colors stay pickable.
  std::vector<double> shares;
  for (const auto& swatch : palette)
    shares.push_back(std::max(total > 0 ? std::max(swatch.weight, 0.0) / total : 1.0 / double(palette.size()), .04));
  const double sum = std::accumulate(shares.begin(), shares.end(), 0.0);
  double start = 0;
  for (std::size_t i = 0; i < palette.size(); ++i) {
    const double share = shares[i] / sum;
    preset.progression.push_back(to_lch(palette[i].color));
    preset.positions.push_back(palette.size() == 1 ? 0.0 : start + share / 2);
    start += share;
  }
  if (palette.size() > 1) {
    // Stretch the first and last centers to the strip ends.
    const double first = preset.positions.front(), last = preset.positions.back();
    for (auto& position : preset.positions) position = (position - first) / std::max(last - first, 1e-9);
  }
  preset.cross = {{.05, -.01, 0}, {}, {-.06, .005, 0}};
  return preset;
}

std::array<double, 3> oklab(core::Color color) {
  const auto lch = core::animation_oklch(color);
  const double radians = lch.hue * std::numbers::pi / 180;
  return {lch.lightness, lch.chroma * std::cos(radians), lch.chroma * std::sin(radians)};
}

core::Color from_oklab(const std::array<double, 3>& lab) {
  return to_color({lab[0], std::hypot(lab[1], lab[2]), std::atan2(lab[2], lab[1]) * 180 / std::numbers::pi});
}

double distance2(const std::array<double, 3>& a, const std::array<double, 3>& b) noexcept {
  return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

}  // namespace

const std::vector<std::string>& color_mixer_preset_names() {
  static const std::vector<std::string> names = [] {
    std::vector<std::string> result;
    for (const auto& preset : presets()) result.push_back(preset.name);
    return result;
  }();
  return names;
}

std::vector<core::Color> color_mixer_preset_colors(const std::string& name) {
  std::vector<core::Color> colors;
  if (const auto* preset = find_preset(name)) {
    for (const auto& stop : preset->progression) colors.push_back(to_color(stop));
    for (const auto& stop : preset->accents) colors.push_back(to_color(stop));
  }
  return colors;
}

bool generate_color_mixer(ColorMixer& mixer, const std::string& name, std::uint64_t seed) {
  const auto* preset = find_preset(name);
  if (!preset) return false;
  replace_paint(mixer, paint_preset(*preset, seed), {name, {}, false, seed});
  return true;
}

void generate_color_mixer(ColorMixer& mixer, std::vector<ColorMixerSwatch> palette, std::uint64_t seed) {
  if (palette.empty()) return;
  const auto preset = palette_preset(palette);
  replace_paint(mixer, paint_preset(preset, seed), {{}, std::move(palette), false, seed});
}

bool remix_color_mixer(ColorMixer& mixer, std::uint64_t seed) {
  if (mixer.origin.cel) return false;
  if (!mixer.origin.preset.empty()) return generate_color_mixer(mixer, mixer.origin.preset, seed);
  auto palette = mixer.origin.colors.empty() ? color_mixer_palette(mixer) : mixer.origin.colors;
  if (palette.empty()) return false;
  generate_color_mixer(mixer, std::move(palette), seed);
  return true;
}

std::vector<ColorMixerSwatch> extract_color_mixer_palette(const std::vector<core::Color>& samples, std::size_t maximum) {
  std::vector<std::array<double, 3>> points;
  for (const auto& sample : samples)
    if (sample.alpha >= .5) points.push_back(oklab(sample));
  if (points.empty() || maximum == 0) return {};
  // Farthest-point seeding from the mean, then Lloyd iterations: deterministic.
  std::array<double, 3> mean{};
  for (const auto& p : points)
    for (std::size_t i = 0; i < 3; ++i) mean[i] += p[i] / double(points.size());
  std::vector<std::array<double, 3>> centers;
  std::vector<double> nearest(points.size(), std::numeric_limits<double>::max());
  auto next = mean;
  while (centers.size() < maximum) {
    centers.push_back(next);
    double far = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
      nearest[i] = std::min(nearest[i], distance2(points[i], centers.back()));
      if (nearest[i] > far) { far = nearest[i]; next = points[i]; }
    }
    if (far < .0004) break;  // remaining samples are within ~0.02 of a center
  }
  std::vector<std::size_t> owner(points.size());
  std::vector<double> weight(centers.size());
  for (int iteration = 0; iteration < 10; ++iteration) {
    std::vector<std::array<double, 3>> sums(centers.size());
    std::fill(weight.begin(), weight.end(), 0.0);
    for (std::size_t i = 0; i < points.size(); ++i) {
      std::size_t best = 0;
      for (std::size_t c = 1; c < centers.size(); ++c)
        if (distance2(points[i], centers[c]) < distance2(points[i], centers[best])) best = c;
      owner[i] = best;
      weight[best] += 1;
      for (std::size_t k = 0; k < 3; ++k) sums[best][k] += points[i][k];
    }
    for (std::size_t c = 0; c < centers.size(); ++c)
      if (weight[c] > 0)
        for (std::size_t k = 0; k < 3; ++k) centers[c][k] = sums[c][k] / weight[c];
  }
  std::vector<std::pair<std::array<double, 3>, double>> kept;
  for (std::size_t c = 0; c < centers.size(); ++c)
    if (weight[c] / double(points.size()) >= .01) kept.emplace_back(centers[c], weight[c] / double(points.size()));
  std::ranges::sort(kept, {}, [](const auto& entry) { return entry.first[0]; });
  std::vector<ColorMixerSwatch> palette;
  for (const auto& [center, share] : kept) palette.push_back({from_oklab(center), share});
  return palette;
}

std::vector<ColorMixerSwatch> color_mixer_palette(const ColorMixer& mixer, std::size_t maximum) {
  std::vector<core::Color> samples;
  for (int y = 0; y < 12; ++y)
    for (int x = 0; x < 80; ++x) {
      const double px = (x + .5) * kColorMixerWidth / 80, py = (y + .5) * kColorMixerHeight / 12;
      if (mixer.pixel(int(px), int(py))[3] < .5F) continue;
      if (const auto color = mixer.color_at(px, py)) samples.push_back(*color);
    }
  return extract_color_mixer_palette(samples, maximum);
}

core::Color cel_highlight(core::Color base) {
  auto value = toward_hue(to_lch(base), 85, 8);
  value.l = std::min(.97, value.l + .12);
  value.c *= .9;
  return to_color(value);
}

core::Color cel_shadow(core::Color base, int depth) {
  auto value = toward_hue(to_lch(base), 265, 12.0 * depth);
  value.l = std::max(.05, value.l - .18 * depth);
  value.c *= 1 + .1 * depth;
  return to_color(value);
}

void generate_cel_shading(ColorMixer& mixer, std::vector<core::Color> bases) {
  if (bases.empty()) return;
  // Bases read left to right by hue, neutrals last by lightness.
  std::ranges::sort(bases, [](const core::Color& a, const core::Color& b) {
    const auto x = core::animation_oklch(a), y = core::animation_oklch(b);
    const bool xn = x.chroma < .03, yn = y.chroma < .03;
    if (xn != yn) return yn;
    return xn ? x.lightness > y.lightness : x.hue < y.hue;
  });
  const int rows = std::max(mixer.view.rows, 3), columns = ColorMixer::grid_columns(rows);
  const auto count = std::min<std::size_t>(bases.size(), std::size_t(columns));
  bases.resize(count);
  // Rows top to bottom: highlight, base, shadow, then a deeper shadow with 4 rows.
  std::vector<std::vector<core::Color>> ramps;
  for (const auto& base : bases) {
    std::vector<core::Color> ramp{cel_highlight(base), base, cel_shadow(base)};
    for (int depth = 2; int(ramp.size()) < rows; ++depth) ramp.push_back(cel_shadow(base, depth));
    ramps.push_back(std::move(ramp));
  }
  std::vector<int> column_of(kColorMixerWidth), row_of(kColorMixerHeight);
  for (int c = 0; c < columns; ++c)
    for (int x = ColorMixer::cell_edge(c, columns, kColorMixerWidth); x < ColorMixer::cell_edge(c + 1, columns, kColorMixerWidth); ++x)
      column_of[std::size_t(x)] = c;
  for (int r = 0; r < rows; ++r)
    for (int y = ColorMixer::cell_edge(r, rows, kColorMixerHeight); y < ColorMixer::cell_edge(r + 1, rows, kColorMixerHeight); ++y)
      row_of[std::size_t(y)] = r;
  ColorMixer scratch;
  scratch.fill_pixels([&](int x, int y) {
    const auto base = std::size_t(column_of[std::size_t(x)]) * count / std::size_t(columns);
    return ramps[base][std::size_t(row_of[std::size_t(y)])];
  });
  replace_paint(mixer, scratch, {{}, {}, true, mixer.origin.seed});
  mixer.view.rows = rows;
  mixer.view.grid = true;
}

}  // namespace vecto::application
