#include "graph_modeling_random.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace vecto::core {
namespace {

// Whole numbers a double still holds exactly.
constexpr double kWholeLimit = 9007199254740992.;

std::uint64_t mix(std::uint64_t value) noexcept {
  // SplitMix64 finalizer.
  value += 0x9E3779B97F4A7C15ull;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31);
}

template <class Value>
std::optional<Value> sample(const GraphValue& value, const GraphElementContext& context, std::string& error) {
  const auto result = sample_graph_element(value, context, error);
  if (result) {
    if (const auto* typed = std::get_if<Value>(&*result)) return *typed;
  }
  if (error.empty()) error = "Random Value input returned an incompatible type.";
  return {};
}

struct RandomInputs final {
  double minimum{}, maximum{}, probability{};
  std::int64_t id{}, seed{};
};

std::optional<RandomInputs> read_inputs(const std::vector<GraphValue>& args, const GraphElementContext& context,
    std::string& error) {
  const auto minimum = sample<double>(args[0], context, error);
  if (!minimum) return {};
  const auto maximum = sample<double>(args[1], context, error);
  if (!maximum) return {};
  const auto probability = sample<double>(args[2], context, error);
  if (!probability) return {};
  const auto id = sample<std::int64_t>(args[3], context, error);
  if (!id) return {};
  const auto seed = sample<std::int64_t>(args[4], context, error);
  if (!seed) return {};
  if (!std::isfinite(*minimum) || !std::isfinite(*maximum) || !std::isfinite(*probability)) {
    error = "Random Value Minimum, Maximum and Probability must be finite Numbers.";
    return {};
  }
  return RandomInputs{*minimum, *maximum, *probability, *id, *seed};
}

double between(const RandomInputs& in, std::uint64_t stream) {
  const double unit = graph_random_unit(in.seed, in.id, stream);
  return in.minimum + (in.maximum - in.minimum) * unit;
}

// A whole number from the whole numbers inside [Minimum, Maximum], both ends included.
std::int64_t whole_between(const RandomInputs& in) {
  const double low = std::clamp(std::ceil(std::min(in.minimum, in.maximum)), -kWholeLimit, kWholeLimit);
  const double high = std::clamp(std::floor(std::max(in.minimum, in.maximum)), -kWholeLimit, kWholeLimit);
  if (high <= low) return static_cast<std::int64_t>(low);
  const double choices = high - low + 1.;
  const double picked = std::floor(graph_random_unit(in.seed, in.id, 1) * choices);
  return static_cast<std::int64_t>(std::min(low + picked, high));
}

GraphValue random_output(const RandomInputs& in, std::string_view output) {
  if (output == "integer") return whole_between(in);
  if (output == "vector") return Point{between(in, 2), between(in, 3)};
  if (output == "boolean") return graph_random_unit(in.seed, in.id, 4) < in.probability;
  return between(in, 0);
}

GraphSocketType random_type(std::string_view output) {
  if (output == "integer") return GraphSocketType::integer;
  if (output == "vector") return GraphSocketType::vector2;
  if (output == "boolean") return GraphSocketType::boolean;
  return GraphSocketType::number;
}

}  // namespace

double graph_random_unit(std::int64_t seed, std::int64_t id, std::uint64_t stream) noexcept {
  std::uint64_t state = mix(static_cast<std::uint64_t>(seed));
  state = mix(state ^ static_cast<std::uint64_t>(id));
  state = mix(state ^ stream);
  // The top 53 bits fill a double's mantissa exactly, so the result never reaches 1.
  return static_cast<double>(state >> 11) * 0x1.0p-53;
}

std::optional<GraphValue> evaluate_graph_random_value(const std::vector<GraphValue>& args, std::string_view socket,
    std::string& error) {
  if (args.size() != 5) {
    error = "Random Value inputs are unavailable.";
    return {};
  }
  auto field = std::make_shared<GraphElementField>();
  field->type = random_type(socket);
  bool per_element{};
  for (const auto& arg : args) {
    const auto* input = std::get_if<GraphElementFieldPtr>(&arg);
    if (!input || !*input) continue;
    per_element = true;
    if ((*input)->depth >= 64 || (*input)->work > kGraphLoopWork - field->work) {
      error = "Sampling expression exceeds its budget.";
      return {};
    }
    field->depth = std::max(field->depth, (*input)->depth + 1);
    field->work += (*input)->work;
  }
  field->sample = [args, output = std::string(socket)](const GraphElementContext& context,
      std::string& error) -> std::optional<GraphValue> {
    const auto inputs = read_inputs(args, context, error);
    if (!inputs) return {};
    return random_output(*inputs, output);
  };
  if (per_element) return GraphElementFieldPtr{field};
  // Plain inputs never read the element context.
  const GraphElementView none;
  return field->sample({none, GraphAttributeDomain::point, 0}, error);
}

}  // namespace vecto::core
