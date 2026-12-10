#include "modifier_demos.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <tuple>

namespace help_demo {
using namespace vecto::core;
std::string name(Kind kind) {
  switch (kind) {
    case Kind::bend: return "bend";
    case Kind::wave: return "wave";
    case Kind::rounding: return "rounding";
    case Kind::trim: return "trim";
    case Kind::twist: return "twist";
    case Kind::taper: return "taper";
    case Kind::envelope: return "envelope";
    case Kind::perspective: return "perspective";
    case Kind::grid_warp: return "grid-warp";
    case Kind::spline: return "spline";
    case Kind::curl: return "curl";
    case Kind::bulge_pinch: return "bulge-pinch";
    case Kind::circle_inversion: return "circle-inversion";
    case Kind::mobius: return "mobius";
    case Kind::julia: return "julia";
    case Kind::spirograph: return "spirograph";
    case Kind::stroke_width: return "stroke-width";
    case Kind::grid_snap: return "grid-snap";
    case Kind::inflate: return "inflate";
    case Kind::angle_snap: return "angle-snap";
    case Kind::slice_extend: return "slice-extend";
  }
  return {};
}
std::vector<Recipe> recipes() {
  std::vector<Recipe> result;
  const auto add = [&](Kind kind, std::string property, std::string label,
                       std::vector<AnimationValue> values, bool discrete = false) -> Recipe& {
    result.push_back({kind, std::move(property), std::move(label), std::move(values), discrete});
    return result.back();
  };
  const auto number = [&](Kind kind, std::string property, std::string label, double low, double high,
                          std::string suffix = "") -> Recipe& {
    auto& recipe = add(kind, std::move(property), std::move(label), {low, high});
    recipe.suffix = std::move(suffix);
    return recipe;
  };
  number(Kind::bend, "bend.strength", "Strength", 0, 120, "°");
  add(Kind::bend, "bend.axis", "Axis", {std::string(bend_axis_name(BendAxis::horizontal)),
      std::string(bend_axis_name(BendAxis::vertical))}, true);
  auto& mode = add(Kind::bend, "bend.mode", "Limited / unlimited", {
      std::string(bend_mode_name(BendMode::limited)), std::string(bend_mode_name(BendMode::unlimited))}, true);
  mode.settings = {{"bend.width", 250.}};
  mode.note = "The cage is narrower than the wordmark, making the behavior outside its limits visible.";
  number(Kind::bend, "bend.width", "Cage width", 240, 560, " px");
  number(Kind::bend, "bend.height", "Cage height", 100, 240, " px").settings = {
      {"bend.axis", std::string(bend_axis_name(BendAxis::vertical))}, {"bend.strength", 65.}};
  number(Kind::bend, "bend.start", "Start limit", 0, .7, "%").display_scale = 100;
  number(Kind::bend, "bend.end", "End limit", .3, 1, "%").display_scale = 100;

  {
    const auto kind = Kind::wave;
    number(kind, "deformer.amplitude", "Amplitude", 0, 22, " px");
    number(kind, "deformer.frequency", "Frequency", 1, 5);
    number(kind, "deformer.phase", "Phase", 0, 360, "°");
    std::vector<AnimationValue> waveforms;
    for (const auto& entry : kWaveWaveformNames) waveforms.emplace_back(std::string(entry.second));
    add(kind, "deformer.wave.waveform", "Waveform", std::move(waveforms), true);
    number(kind, "deformer.wave.skew", "Skew", -80, 80, "%").settings = {
        {"deformer.wave.waveform", std::string(wave_waveform_name(WaveWaveform::triangle))}};
    number(kind, "deformer.wave.roundness", "Roundness", 0, 100, "%").settings = {
        {"deformer.wave.waveform", std::string(wave_waveform_name(WaveWaveform::square))}};
    const std::string scallop(wave_waveform_name(WaveWaveform::scallop));
    number(kind, "deformer.wave.fullness", "Fullness", 0, 100, "%").settings = {
        {"deformer.wave.waveform", scallop}};
    std::vector<AnimationValue> biases;
    for (const auto& entry : kWaveBiasNames) biases.emplace_back(std::string(entry.second));
    add(kind, "deformer.wave.bias", "Bias", std::move(biases), true).settings = {
        {"deformer.wave.waveform", scallop}, {"deformer.wave.fullness", 100.}};
    auto& space = add(kind, "deformer.space-mode", "Along Curve / Linear / Radial / Angular", {
        std::string(deformer_space_mode_name(DeformerSpaceMode::along_curve)),
        std::string(deformer_space_mode_name(DeformerSpaceMode::field_2d)),
        std::string(deformer_space_mode_name(DeformerSpaceMode::radial)),
        std::string(deformer_space_mode_name(DeformerSpaceMode::angular))}, true);
    space.note = "Only the wordmark's strokes are drawn. Compare contour-normal displacement with the cage-wide spaces.";
    add(kind, "bend.axis", "Field axis", {std::string(bend_axis_name(BendAxis::horizontal)),
        std::string(bend_axis_name(BendAxis::vertical))}, true);
  }
  number(Kind::rounding, "rounding.radius", "Radius", 0, 24, " px");
  auto& shared = add(Kind::rounding, "rounding.shared_limit", "Shared limit", {false, true}, true);
  shared.settings = {{"rounding.radius", 22.}};
  shared.note = "A large radius makes neighboring corners compete for the short edges in E and T.";

  number(Kind::trim, "trim.end", "Draw on — End", 0, 1, "%").display_scale = 100;
  number(Kind::trim, "trim.start", "Start", 0, 1, "%").display_scale = 100;
  auto& offset = number(Kind::trim, "trim.offset", "Path offset", 0, 1, "%");
  offset.display_scale = 100; offset.settings = {{"trim.end", .3}};
  auto& distribution = add(Kind::trim, "trim.distribution", "Simultaneous / sequential", {
      std::string("simultaneous"), std::string("sequential")}, true);
  distribution.settings = {{"trim.end", .45}};
  auto& units = add(Kind::trim, "trim.units", "Percentage / distance", {
      std::string("percentage"), std::string("distance")}, true);
  units.settings = {{"trim.end", .35}, {"trim.distance_end", 100.}};
  units.note = "Percentage uses 35% of each contour; Distance shows the first 100 px. Compare letters of different perimeter.";
  auto& network = add(Kind::trim, "trim.connected_network", "Connected network", {false, true}, true);
  network.network = true; network.settings = {{"trim.end", .45}};
  network.note = "The wordmark remains above a branched stroke. Shared endpoints in the helper reveal how trimming crosses junctions.";
  auto& iterations = add(Kind::trim, "trim.iterations", "Iterations", {
      std::int64_t{1}, std::int64_t{2}, std::int64_t{3}, std::int64_t{4}, std::int64_t{6}}, true);
  iterations.settings = {{"trim.end", .4}};
  for (const auto& [field, label] : {std::pair{"start_variation", "Start variation"},
       {"end_variation", "End variation"}, {"offset_variation", "Offset variation"}}) {
    auto& r = number(Kind::trim, std::string("trim.") + field, label, 0, 70, "%");
    r.settings = {{"trim.iterations", std::int64_t{5}}, {"trim.end", .35}};
  }
  auto& seed = add(Kind::trim, "trim.seed", "Variation seed", {
      std::int64_t{1}, std::int64_t{2}, std::int64_t{3}, std::int64_t{4}}, true);
  seed.settings = {{"trim.iterations", std::int64_t{5}}, {"trim.end", .35}, {"trim.offset_variation", 60.}};
  for (const auto& [field, label, value] : {std::tuple{"speed", "Speed over time", 35.},
       {"speed_variation", "Speed variation over time", 70.}}) {
    auto& r = number(Kind::trim, std::string("trim.") + field, label, value, value, field == std::string("speed") ? "%/s" : "%");
    r.time = true; r.settings = {{"trim.iterations", std::int64_t{4}}, {"trim.end", .3}, {"trim.speed", 35.}};
    r.note = "The displayed setting stays fixed while the playhead advances through three seconds.";
  }
  for (const auto& [field, label, low, high] : {
       std::tuple{"distance_start", "Distance start", 0., 160.},
       {"distance_end", "Distance end", 0., 360.}, {"distance_offset", "Distance offset", 0., 360.}}) {
    auto& r = number(Kind::trim, std::string("trim.") + field, label, low, high, " px");
    r.settings = {{"trim.units", std::string("distance")}, {"trim.distance_end", 200.}};
  }
  auto& speed = number(Kind::trim, "trim.distance_speed", "Distance speed over time", 90, 90, " px/s");
  speed.time = true; speed.settings = {{"trim.units", std::string("distance")}, {"trim.distance_end", 90.}};
  speed.note = "A 90 px interval travels at 90 px per second. The slider scrubs time.";
  auto& reverse = add(Kind::trim, "trim.reverse", "Reverse order", {false, true}, true);
  reverse.settings = {{"trim.end", .4}};
  append_deformer_recipes(result);
  return result;
}
} // namespace help_demo
