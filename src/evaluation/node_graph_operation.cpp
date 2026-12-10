#include "vecto/core/node_graph.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/graph_elements.hpp"
#include "vecto/core/noise_animation.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <sstream>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

std::optional<GraphValue> graph_operation(const PropertyGraphNode& node,
    const std::vector<GraphValue>& args, double seconds, std::string& error) {
  using K = PropertyGraphNodeKind;
  const auto fail = [&](std::string text) -> std::optional<GraphValue> { error = std::move(text); return {}; };
  const auto kind = node.kind;
  if (std::ranges::any_of(args, [](const auto& value) { return std::holds_alternative<GraphElementFieldPtr>(value); }))
    return graph_element_operation(node, args, seconds, error);
  if (std::ranges::any_of(args, [](const auto& value) { return std::holds_alternative<GraphParticleFieldPtr>(value); }))
    return graph_particle_field_operation(node, args, seconds, error);
  if (kind == K::curve_map) {
    // In range -> curve (identity when empty) -> out range, per Vec2D component.
    if (args.size() != 5 || !std::ranges::all_of(args.begin() + 1, args.end(), [](const auto& v) { return std::holds_alternative<double>(v); }))
      return fail("Curve Map ranges require Number values.");
    const double in_min = std::get<double>(args[1]), in_max = std::get<double>(args[2]);
    const double out_min = std::get<double>(args[3]), out_max = std::get<double>(args[4]);
    if (in_min == in_max) return fail("Input range must have nonzero length.");
    const auto map = [&](double value) -> std::optional<double> {
      const double t = std::clamp((value - in_min) / (in_max - in_min), 0., 1.);
      const auto y = node.shape_profile.empty() ? std::optional{t} : evaluate_spline_profile(node.shape_profile, t);
      if (!y) return {};
      return out_min + *y * (out_max - out_min);
    };
    if (const auto* point = std::get_if<Point>(&args[0])) {
      const auto x = map(point->x), y = map(point->y);
      if (!x || !y) return fail("Curve Map profile is invalid.");
      return GraphValue{Point{*x, *y}};
    }
    const auto* number = std::get_if<double>(&args[0]);
    if (!number) return fail("Curve Map requires a Number or Vec2D value.");
    const auto mapped = map(*number);
    if (!mapped || !std::isfinite(*mapped)) return fail("Curve Map profile is invalid.");
    return GraphValue{*mapped};
  }
  if (kind == K::vector3) {
    if (args.size() != 3 || !std::ranges::all_of(args, [](const auto& v) { return std::holds_alternative<double>(v); }))
      return fail("Vector3 requires three Number components.");
    return SpatialPoint{std::get<double>(args[0]), std::get<double>(args[1]), std::get<double>(args[2])};
  }
  if (kind == K::vector3_x || kind == K::vector3_y || kind == K::vector3_z) {
    const auto* v = args.empty() ? nullptr : std::get_if<SpatialPoint>(&args[0]);
    if (!v) return fail("Vector3 component requires a Vector3 value.");
    return kind == K::vector3_x ? v->x : kind == K::vector3_y ? v->y : v->z;
  }
  if (graph_is_vector_math(kind)) return graph_vector_operation(kind, args, error);
  if (graph_node_category(kind) == "String") return graph_string_operation(kind, args, error);
  if (kind == K::select) {
    const auto* condition = std::get_if<bool>(&args[0]);
    if (!condition || args[1].index() != args[2].index()) return fail("Select needs a Boolean and two values of the same type.");
    return *condition ? args[1] : args[2];
  }
  if (kind == K::equal) {
    if (args[0].index() != args[1].index()) return fail("Equal requires matching types; use an explicit conversion.");
    if (const auto* a = std::get_if<Color>(&args[0]))
      return GraphValue{color_in_space(*a, ColorSpace::linear_srgb) == color_in_space(std::get<Color>(args[1]), ColorSpace::linear_srgb)};
    return GraphValue{args[0] == args[1]};
  }
  if (kind == K::logical_and || kind == K::logical_or || kind == K::logical_not) {
    const auto* a = std::get_if<bool>(&args[0]);
    const auto* b = args.size() > 1 ? std::get_if<bool>(&args[1]) : a;
    if (!a || !b) return fail("Logic inputs require Boolean values.");
    return GraphValue{kind == K::logical_not ? !*a : kind == K::logical_and ? *a && *b : *a || *b};
  }
  if (kind == K::vector_x || kind == K::vector_y) {
    const auto* point = std::get_if<Point>(&args[0]);
    if (!point) return fail("Connect a Vector2 value.");
    return GraphValue{kind == K::vector_x ? point->x : point->y};
  }
  if (kind == K::color_red || kind == K::color_green || kind == K::color_blue || kind == K::color_alpha) {
    const auto* color = std::get_if<Color>(&args[0]);
    if (!color) return fail("Connect a Color value.");
    const auto c = color_in_space(*color, ColorSpace::linear_srgb);
    return GraphValue{kind == K::color_red ? c.red : kind == K::color_green ? c.green : kind == K::color_blue ? c.blue : c.alpha};
  }
  if (kind == K::to_number) {
    if (const auto* v = std::get_if<std::int64_t>(&args[0])) return GraphValue{double(*v)};
    if (const auto* v = std::get_if<bool>(&args[0])) return GraphValue{*v ? 1. : 0.};
    return fail("Connect an Integer or Boolean value.");
  }
  if ((kind == K::less || kind == K::greater) && std::holds_alternative<std::int64_t>(args[0])) {
    const auto* b = std::get_if<std::int64_t>(&args[1]);
    if (!b) return fail("Comparison inputs must have the same numeric type.");
    const auto a = std::get<std::int64_t>(args[0]);
    return GraphValue{kind == K::less ? a < *b : a > *b};
  }
  std::array<double, 5> numbers{};
  for (std::size_t i = 0; i < std::min(args.size(), numbers.size()); ++i) {
    const auto* number = std::get_if<double>(&args[i]);
    if (!number) return fail("This input requires Number; use an explicit conversion.");
    numbers[i] = *number;
  }
  const auto a = numbers[0], b = numbers[1], c = numbers[2];
  double value{};
  switch (kind) {
    case K::add: value = a + b; break;
    case K::subtract: value = a - b; break;
    case K::multiply: value = a * b; break;
    case K::divide: if (b == 0) return fail("Cannot divide by zero."); value = a / b; break;
    case K::minimum: value = std::min(a, b); break;
    case K::maximum: value = std::max(a, b); break;
    case K::absolute: value = std::abs(a); break;
    case K::negate: value = -a; break;
    case K::power: value = std::pow(a, b); break;
    case K::square_root: value = std::sqrt(a); break;
    case K::floor: value = std::floor(a); break;
    case K::ceil: value = std::ceil(a); break;
    case K::round: value = std::round(a); break;
    case K::modulo: if (b == 0) return fail("Cannot take modulo zero."); value = std::fmod(a, b); break;
    case K::sine: value = std::sin(a); break;
    case K::cosine: value = std::cos(a); break;
    case K::clamp: if (b > c) return fail("Minimum must not exceed maximum."); value = std::clamp(a, b, c); break;
    case K::lerp: value = a + (b - a) * c; break;
    case K::map_range: if (b == c) return fail("Input range must have nonzero length."); value = numbers[3] + (a - b) / (c - b) * (numbers[4] - numbers[3]); break;
    case K::less: return GraphValue{a < b};
    case K::greater: return GraphValue{a > b};
    case K::to_boolean: return GraphValue{a != 0};
    case K::to_integer:
      if (std::abs(a) > 2147483647.) return fail("Integer conversion is outside the supported 32-bit range.");
      return GraphValue{std::int64_t(std::llround(a))};
    case K::degrees_to_radians: value = a * std::numbers::pi / 180.; break;
    case K::radians_to_degrees: value = a * 180. / std::numbers::pi; break;
    case K::vector2: return GraphValue{Point{a, b}};
    case K::color: {
      const Color color{a, b, c, numbers[3], ColorSpace::linear_srgb};
      if (!valid_color(color)) return fail("Color alpha must be in [0, 1].");
      return GraphValue{color};
    }
    case K::noise: {
      if (c <= 0 || numbers[3] <= 0) return fail("Noise domain width and height must be positive.");
      auto noise = node.noise;
      for (std::size_t port = 5; port < args.size(); ++port) {
        const bool applied = std::visit([&](const auto& value) {
          using T = std::decay_t<decltype(value)>;
          if constexpr (!std::is_constructible_v<AnimationValue, T> || std::is_same_v<T, Color>) return false;
          else {
            const auto field = graph_noise_input_field(port);
            // Unwired ports carry the stored percent; only a wired value is a factor.
            if constexpr (std::is_same_v<T, double>) {
              if (graph_noise_factor_field(field) && graph_input(node, port))
                return apply_noise_animation_value(noise, field, AnimationValue{value * kGraphNoiseFactorPercent});
            }
            return apply_noise_animation_value(noise, field, AnimationValue{value});
          }
        }, args[port]);
        if (!applied) return fail("Noise parameter requires its declared type and a valid value.");
      }
      normalize_sampled_noise(noise);
      noise.w = numbers[4];
      // A connected Evolution replaces the shared automatic Speed clock.
      if (noise.use_w && !node.inputs[4]) noise.w = std::clamp(noise.w + noise.speed * seconds, -1000000., 1000000.);
      if (graph_noise_output_name(node.noise_output).empty()) return fail("Invalid Noise output type.");
      const auto components = node.noise_output == GraphNoiseOutput::scalar ? 1u : node.noise_output == GraphNoiseOutput::vector2 ? 2u : 3u;
      std::array<double, 3> samples{};
      const auto seed = static_cast<std::uint32_t>(noise.seed);
      for (std::uint32_t axis = 0; axis < components; ++axis) {
        // X preserves scalar noise. Distinct unsigned offsets decorrelate Y/Z,
        // with defined wrapping at either seed limit.
        const auto offset = axis * 0x9e3779b9u;
        noise.seed = std::bit_cast<std::int32_t>(seed + offset);
        const auto sample = sample_scalar_noise(noise, {c, numbers[3]}, {a, b});
        if (!sample) return fail("Invalid canonical Noise settings or domain.");
        samples[axis] = node.noise_normalize ? *sample * .5 + .5 : *sample;
      }
      if (node.noise_output == GraphNoiseOutput::vector2) return GraphValue{Point{samples[0], samples[1]}};
      if (node.noise_output == GraphNoiseOutput::vector3) return GraphValue{SpatialPoint{samples[0], samples[1], samples[2]}};
      value = samples[0];
      break;
    }
    default: return fail("Node operation is unavailable.");
  }
  if (!std::isfinite(value)) return fail("Node produced a nonfinite Number.");
  return GraphValue{value};
}

}  // namespace vecto::core
