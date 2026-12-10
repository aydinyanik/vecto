#include "node_preset_definitions.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include <deque>
#include <numbers>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;

// A wire source: another node's output (optionally a named socket) or a literal.
struct Src final {
  std::optional<Uuid> node;
  std::string socket;
  double literal{};
};
Src lit(double value) { return {{}, {}, value}; }
std::string version(std::string_view preset, bool vector);

// Builds one Node FX group definition. Every preset exposes Strength first and
// blends from the incoming Value (0) to its effect (1).
class Builder final {
 public:
  // Time presets omit Value: they only compute where the property is sampled.
  Builder(std::string name, std::string preset, bool vector, bool value = true) : vector_(vector) {
    group_.id = make_uuid_v7(); group_.name = std::move(name); group_.preset = std::move(preset);
    if (value) value_ = input(type(), "Value", 0, "The incoming property value.");
    strength_ = input(GraphSocketType::number, "Strength", 1, "Fades from the incoming value (0) to the full effect (1).", 0, 100);
  }
  [[nodiscard]] GraphSocketType type() const { return vector_ ? GraphSocketType::vector2 : GraphSocketType::number; }
  [[nodiscard]] bool vector() const { return vector_; }
  // Adds an interface input and returns it as a wire source.
  Src input(GraphSocketType socket_type, std::string name, double initial, std::string description = {},
            double minimum = -100000, double maximum = 100000, std::string unit = {}) {
    return input_value(socket_type, std::move(name), initial, std::move(description), minimum, maximum, std::move(unit));
  }
  Src input_value(GraphSocketType socket_type, std::string name, AnimationValue initial, std::string description = {},
                  double minimum = -100000, double maximum = 100000, std::string unit = {}) {
    auto spec = make_graph_socket(socket_type, std::move(name));
    const auto* number = std::get_if<double>(&initial);
    spec.initial = initial; spec.initial_y = socket_type == GraphSocketType::vector2 && number ? *number : 0.;
    spec.minimum = minimum; spec.maximum = maximum; spec.description = std::move(description); spec.unit = std::move(unit);
    group_.group_inputs.push_back(spec);
    return {interface_id_, spec.id.text()};
  }
  // A typed input (Number or Vec2D, matching the preset target).
  Src typed(std::string name, double initial, std::string description = {}, double minimum = -100000, double maximum = 100000) {
    return input(type(), std::move(name), initial, std::move(description), minimum, maximum);
  }
  [[nodiscard]] Src value() const { return value_; }
  // Creates a node with the given port sources; unconnected ports keep literals.
  Src op(K kind, std::vector<std::pair<std::size_t, Src>> ports) {
    auto& node = add(kind);
    for (auto& [port, source] : ports) {
      if (source.node) {
        node.inputs[port] = source.node; node.input_outputs[port] = source.socket;
      } else if (graph_vector_input(kind, port)) node.vector_values[port] = {source.literal, source.literal};
      else node.input_values[port] = source.literal;
    }
    return {node.id, {}};
  }
  Src op(K kind, Src a) { return op(kind, {{0, std::move(a)}}); }
  Src op(K kind, Src a, Src b) { return op(kind, {{0, std::move(a)}, {1, std::move(b)}}); }
  Src op(K kind, Src a, Src b, Src c) { return op(kind, {{0, std::move(a)}, {1, std::move(b)}, {2, std::move(c)}}); }
  // Type-generic arithmetic on Value-typed sources; Number operands broadcast.
  Src add_typed(Src a, Src b) { return op(vector_ ? K::vector_add : K::add, std::move(a), std::move(b)); }
  Src sub_typed(Src a, Src b) { return op(vector_ ? K::vector_subtract : K::subtract, std::move(a), std::move(b)); }
  Src mul_typed(Src a, Src b) { return op(vector_ ? K::vector_multiply : K::multiply, std::move(a), std::move(b)); }
  Src mul_add_typed(Src a, Src b, Src c) {
    return vector_ ? op(K::vector_multiply_add, std::move(a), std::move(b), std::move(c)) : op(K::add, op(K::multiply, std::move(a), std::move(b)), std::move(c));
  }
  // One smooth or stepped noise channel in [-1, 1].
  Src noise(Src evolution, Src seed, double lane, ScalarNoiseFamily family, std::uint32_t octaves) {
    auto& node = add(K::noise);
    node.noise.family = family; node.noise.octaves = octaves; node.noise.frequency = 1;
    node.noise.use_w = true; node.noise.speed = 0; node.input_values[1] = lane;
    node.inputs[0] = seed.node; node.input_outputs[0] = seed.socket;
    node.inputs[4] = evolution.node; node.input_outputs[4] = evolution.socket;
    return {node.id, {}};
  }
  // Per-component noise: one channel for Number, independent X/Y lanes for Vec2D.
  Src noise_typed(Src evolution, Src seed, ScalarNoiseFamily family, std::uint32_t octaves) {
    const auto x = noise(evolution, seed, 0, family, octaves);
    return vector_ ? op(K::vector2, x, noise(evolution, seed, 1737, family, octaves)) : x;
  }
  Src seconds() { return op(K::time_seconds, std::vector<std::pair<std::size_t, Src>>{}); }
  Src text(std::string value) {
    auto& node = add(K::string); node.string_values[0] = std::move(value);
    return {node.id, {}};
  }
  // Named outputs for presets whose result is not the incoming value's type.
  NodeGraphTag finish_outputs(std::vector<std::pair<GraphSocketDefinition, Src>> outputs) {
    group_.group_outputs.clear();
    for (const auto& [spec, source] : outputs) group_.group_outputs.push_back(spec);
    auto& out = add(K::group_output);
    interface(out, group_.group_outputs);
    for (std::size_t i = 0; i < outputs.size(); ++i) { out.inputs[i] = outputs[i].second.node; out.input_outputs[i] = outputs[i].second.socket; }
    return finish_group();
  }
  [[nodiscard]] Src strength() const { return strength_; }
  // Value + (effect - Value) * Strength, wired to the single Value output.
  NodeGraphTag finish(Src effect) {
    const auto delta = sub_typed(std::move(effect), value_);
    const auto scaled = vector_ ? op(K::vector_scale, {{0, delta}, {3, strength_}}) : op(K::multiply, delta, strength_);
    const auto result = add_typed(value_, scaled);
    group_.group_outputs = {make_graph_socket(type(), "Value")};
    auto& out = add(K::group_output);
    interface(out, group_.group_outputs);
    out.inputs[0] = result.node; out.input_outputs[0] = result.socket;
    return finish_group();
  }
  // Time presets output the sampling Time for Read Property · At Time and pass
  // Strength through; the attached graph blends incoming and sampled values.
  NodeGraphTag finish_time(Src time) {
    group_.group_outputs = {make_graph_socket(GraphSocketType::number, "Time"), make_graph_socket(GraphSocketType::number, "Strength")};
    auto& out = add(K::group_output);
    interface(out, group_.group_outputs);
    out.inputs[0] = time.node; out.input_outputs[0] = time.socket;
    out.inputs[1] = strength_.node; out.input_outputs[1] = strength_.socket;
    return finish_group();
  }

 private:
  PropertyGraphNode& add(K kind) {
    auto& node = nodes_.emplace_back();
    node.id = make_uuid_v7(); node.kind = kind; node.input_values = graph_input_defaults(kind);
    node.position = {220. * double(nodes_.size() % 6), 160. * double(nodes_.size() / 6)};
    node.inputs.resize(std::max(node.inputs.size(), graph_node_type(kind)->input_count));
    node.input_outputs.resize(node.inputs.size());
    return node;
  }
  void interface(PropertyGraphNode& node, const std::vector<GraphSocketDefinition>& specs) {
    node.group_definition = group_.id; node.input_properties.clear(); node.group_values.clear();
    for (const auto& spec : specs) {
      node.input_properties.push_back(spec.id.text());
      node.group_values.push_back({spec.id, spec.initial, spec.initial_y, spec.initial_z});
    }
    node.inputs.resize(std::max(node.inputs.size(), specs.size())); node.input_outputs.resize(node.inputs.size());
  }
  NodeGraphTag finish_group() {
    PropertyGraphNode in; in.id = *interface_id_; in.kind = K::group_input; in.position = {-260, 0};
    interface(in, group_.group_inputs);
    group_.nodes.assign(nodes_.begin(), nodes_.end());
    group_.nodes.insert(group_.nodes.begin(), std::move(in));
    return std::move(group_);
  }
  bool vector_;
  NodeGraphTag group_;
  std::optional<Uuid> interface_id_{make_uuid_v7()};
  Src value_, strength_;
  std::deque<PropertyGraphNode> nodes_;
};

NodeGraphTag driven(std::string_view id, std::string name, bool vector) {
  Builder b(std::move(name), version(id, vector), vector);
  const auto weight = b.input(GraphSocketType::number, "Weight", 0, id == "audio_reactive" ? "The sound's level (0–1)." : "The Field's weight (0–1) at the object.", 0, 1);
  const auto amount = b.typed("Amount", 100, "Added at full weight, per component.");
  return b.finish(b.mul_add_typed(weight, amount, b.value()));
}
NodeGraphTag stick(std::string name, bool vector) {
  Builder b(std::move(name), version("stick_surface", vector), vector);
  const auto hit_position = b.typed("Hit Position", 0, "Where the downward ray meets the surface.");
  const auto hit = b.input_value(GraphSocketType::boolean, "Hit", false, "Whether the ray found the surface.");
  const auto offset = b.input(GraphSocketType::number, "Offset", 0, "Distance kept above the surface.", -100000, 100000);
  // Canvas Y grows downward: above the surface is a smaller Y.
  const auto lifted = b.op(K::vector_subtract, hit_position, b.op(K::vector2, lit(0), offset));
  return b.finish(b.op(K::select, hit, lifted, b.value()));
}
NodeGraphTag roll(std::string name) {
  Builder b(std::move(name), version("roll", true), true);
  const auto rolled = b.typed("Rolled Position", 0, "Where the outline rests on the ground.");
  const auto rotation = b.input(GraphSocketType::number, "Rotation", 0, "The incoming rotation.");
  const auto rolled_rotation = b.input(GraphSocketType::number, "Rolled Rotation", 0, "Rotation from rolling without slipping.");
  const auto position = b.add_typed(b.value(), b.op(K::vector_scale, {{0, b.sub_typed(rolled, b.value())}, {3, b.strength()}}));
  const auto angle = b.op(K::add, rotation, b.op(K::multiply, b.op(K::subtract, rolled_rotation, rotation), b.strength()));
  return b.finish_outputs({{make_graph_socket(GraphSocketType::vector2, "Position"), position},
                           {make_graph_socket(GraphSocketType::number, "Rotation"), angle}});
}
NodeGraphTag counter(std::string name) {
  Builder b(std::move(name), version("counter", false), false, false);
  const auto count = b.input(GraphSocketType::number, "Value", 0, "The number shown; key it to count.");
  const auto format = b.input_value(GraphSocketType::string, "Format", std::string("{0:.0f}"),
      "Template: {0:.2f} shows two decimals; text around {0} is kept, e.g. ${0:.0f}M.");
  const auto shown = b.op(K::format, {{0, format}, {1, b.op(K::multiply, count, b.strength())}});
  return b.finish_outputs({{make_graph_socket(GraphSocketType::string, "Text"), shown}});
}
NodeGraphTag timecode(std::string name) {
  Builder b(std::move(name), version("timecode", false), false, false);
  const auto show_record = b.input_value(GraphSocketType::boolean, "Record Timecode", true, "Sequence timecode at the playhead.");
  const auto show_source = b.input_value(GraphSocketType::boolean, "Source Timecode", false, "The clip's media timecode at the playhead.");
  const auto show_shot = b.input_value(GraphSocketType::boolean, "Shot", true, "Shot name, frame in shot and shot length.");
  const auto show_countdown = b.input_value(GraphSocketType::boolean, "Countdown to Cut", false, "Frames left in the current shot.");
  const auto separator = b.input_value(GraphSocketType::string, "Separator", std::string("   "), "Text placed between the shown parts.");
  const auto record = b.input_value(GraphSocketType::string, "Record TC", std::string{});
  const auto source = b.input_value(GraphSocketType::string, "Source TC", std::string{});
  const auto shot = b.input_value(GraphSocketType::string, "Shot Name", std::string{});
  const auto frame = b.input_value(GraphSocketType::integer, "Frame in Shot", std::int64_t{});
  const auto length = b.input_value(GraphSocketType::integer, "Shot Length", std::int64_t{});
  const auto remaining = b.input_value(GraphSocketType::integer, "Frames to Cut", std::int64_t{});
  const auto empty = b.text({});
  const auto pick = [&](Src show, Src text) { return b.op(K::select, show, text, empty); };
  // Clip parts appear only while a clip is under the playhead (its Source TC is non-empty).
  const auto in_clip = b.op(K::logical_not, b.op(K::equal, source, empty));
  const auto clip_shown = [&](Src show) { return b.op(K::logical_and, show, in_clip); };
  std::vector<Src> parts{
      pick(show_record, record),
      pick(clip_shown(show_source), b.op(K::concatenate, b.text("SRC "), source)),
      pick(clip_shown(show_shot), b.op(K::format, {{0, b.text("{0}  {1:04d}/{2:04d}")}, {1, shot}, {2, frame}, {3, length}})),
      pick(clip_shown(show_countdown), b.op(K::format, {{0, b.text("CUT -{0:04d}")}, {1, remaining}}))};
  // Join the non-empty parts with the separator.
  auto joined = parts.front();
  for (std::size_t i = 1; i < parts.size(); ++i) {
    const auto both = b.op(K::concatenate, b.op(K::concatenate, joined, separator), parts[i]);
    const auto take_part = b.op(K::select, b.op(K::equal, joined, empty), parts[i], both);
    joined = b.op(K::select, b.op(K::equal, parts[i], empty), joined, take_part);
  }
  return b.finish_outputs({{make_graph_socket(GraphSocketType::string, "Text"), joined},
                           {make_graph_socket(GraphSocketType::number, "Opacity"), b.strength()}});
}
std::string version(std::string_view preset, bool vector) { return std::string(preset) + (vector ? ".vector2" : ".number") + ".v4"; }

// Normalized cycle position x = time * Speed + Phase and its fraction in [0, 1).
std::pair<Src, Src> cycle(Builder& b, Src speed, Src phase) {
  const auto x = b.op(K::add, b.op(K::multiply, b.seconds(), speed), phase);
  return {x, b.op(K::subtract, x, b.op(K::floor, x))};
}
NodeGraphTag oscillator(std::string_view id, std::string name, bool vector) {
  Builder b(std::move(name), version(id, vector), vector);
  const auto speed = b.input(GraphSocketType::number, "Speed", 1, "Cycles per second.", 0, 1000, "Hz");
  const auto amount = b.typed("Amount", 10, "Peak deviation from the incoming value, per component.", 0);
  const auto phase = b.input(GraphSocketType::number, "Phase", 0, "Cycle offset (0–1).", -1000, 1000);
  const auto [x, frac] = cycle(b, speed, phase);
  Src wave;
  if (id == "sine") wave = b.op(K::sine, b.op(K::multiply, x, lit(2 * std::numbers::pi)));
  else if (id == "square") wave = b.op(K::add, b.op(K::multiply, b.op(K::floor, b.op(K::multiply, frac, lit(2))), lit(-2)), lit(1));
  else if (id == "sawtooth") wave = b.op(K::add, b.op(K::multiply, frac, lit(2)), lit(-1));
  else wave = b.op(K::add, b.op(K::multiply, b.op(K::absolute, b.op(K::add, frac, lit(-.5))), lit(-4)), lit(1));
  return b.finish(b.mul_add_typed(wave, amount, b.value()));
}
NodeGraphTag random(std::string_view id, std::string name, bool vector) {
  Builder b(std::move(name), version(id, vector), vector);
  if (id == "jitter") {
    const auto amount = b.typed("Amount", 10, "Maximum deviation per frame, per component.", 0);
    const auto seed = b.input(GraphSocketType::number, "Seed", 0, "Changes the random pattern.");
    // A new white-noise value every frame; the half offset avoids lattice points.
    const auto frame = b.op(K::add, b.op(K::time_frame, std::vector<std::pair<std::size_t, Src>>{}), lit(.5));
    const auto n = b.noise_typed(frame, b.op(K::multiply, seed, lit(3700)), ScalarNoiseFamily::white, 1);
    return b.finish(b.mul_add_typed(n, amount, b.value()));
  }
  const bool step = id == "random_step";
  const auto speed = step ? b.input(GraphSocketType::number, "Rate", 4, "New random values per second.", .01, 1000, "Hz")
      : b.input(GraphSocketType::number, "Speed", id == "smooth_noise" ? .5 : 2, "Wiggles per second.", 0, 1000, "Hz");
  const auto amount = b.typed("Amount", 10, "Maximum deviation from the incoming value, per component.", 0);
  const auto seed = b.input(GraphSocketType::number, "Seed", 0, "Changes the random pattern.");
  auto evolution = b.op(K::multiply, b.seconds(), speed);
  if (step) evolution = b.op(K::add, b.op(K::floor, evolution), lit(.5));
  const auto family = step ? ScalarNoiseFamily::white : id == "smooth_noise" ? ScalarNoiseFamily::smooth_fbm : ScalarNoiseFamily::perlin;
  const auto n = b.noise_typed(evolution, b.op(K::multiply, seed, lit(3700)), family, id == "smooth_noise" ? 4 : 1);
  return b.finish(b.mul_add_typed(n, amount, b.value()));
}
NodeGraphTag shape(std::string_view id, std::string name, bool vector) {
  Builder b(std::move(name), version(id, vector), vector);
  const auto v = b.value();
  if (id == "clamp") {
    const auto low = b.typed("Minimum", -100), high = b.typed("Maximum", 100);
    return b.finish(vector ? b.op(K::vector_maximum, b.op(K::vector_minimum, v, high), low) : b.op(K::clamp, v, low, high));
  }
  if (id == "snap") {
    const auto step = b.typed("Step", 10, "Grid spacing per component; zero disables snapping.", 0);
    if (vector) return b.finish(b.op(K::vector_snap, b.op(K::vector_multiply_add, step, lit(.5), v), step));
    // Round to the nearest multiple; a zero step leaves the value unchanged.
    const auto safe = b.op(K::maximum, step, lit(1e-9));
    return b.finish(b.op(K::multiply, b.op(K::floor, b.op(K::add, b.op(K::divide, v, safe), lit(.5))), safe));
  }
  // The ranges and curve live on the attached graph's Curve Map node.
  if (id == "remap") return b.finish(b.typed("Mapped", 0, "The value mapped through the Curve Map node."));
  const auto scale = b.typed("Scale", 1), offset = b.typed("Offset", 0);
  return b.finish(b.mul_add_typed(v, scale, offset));
}
NodeGraphTag time_shift(std::string_view id, std::string name, bool vector) {
  Builder b(std::move(name), version(id, vector), vector, false);
  const auto t = b.seconds();
  Src time;
  if (id == "delay") {
    time = b.op(K::subtract, t, b.input(GraphSocketType::number, "Delay", .5, "Seconds behind the timeline.", -10000, 10000, "s"));
  } else if (id == "hold") {
    const auto rate = b.input(GraphSocketType::number, "Rate", 6, "Held samples per second.", .01, 1000, "Hz");
    time = b.op(K::divide, b.op(K::floor, b.op(K::multiply, t, rate)), rate);
  } else {
    const auto start = b.input(GraphSocketType::number, "Start", 0, "Loop begins here; earlier times play normally.", -10000, 10000, "s");
    const auto duration = b.input(GraphSocketType::number, "Duration", 1, "Length of the repeated segment.", .01, 10000, "s");
    const auto x = b.op(K::divide, b.op(K::subtract, t, start), duration);
    // Active from Start: floor(x) + 1 clamped to [0, 1].
    const auto active = b.op(K::clamp, b.op(K::add, b.op(K::floor, x), lit(1)), lit(0), lit(1));
    Src phase;
    if (id == "loop") phase = b.op(K::subtract, x, b.op(K::floor, x));
    else {
      const auto half = b.op(K::multiply, x, lit(.5));
      const auto frac = b.op(K::subtract, half, b.op(K::floor, half));
      phase = b.op(K::subtract, lit(1), b.op(K::absolute, b.op(K::add, b.op(K::multiply, frac, lit(2)), lit(-1))));
    }
    const auto target = b.op(K::add, start, b.op(K::multiply, phase, duration));
    time = b.op(K::lerp, t, target, active);
  }
  return b.finish_time(time);
}
} // namespace

NodeGraphTag build_track_link_group(bool vector) {
  Builder b("Track Link", version("track_link", vector), vector);
  const auto track = b.typed("Track", 0, "The track's position in the property's units.");
  const auto valid = b.input_value(GraphSocketType::boolean, "Valid", false, "Whether the track has a usable sample on this frame.");
  const auto offset = b.typed("Offset", 0, "Captured when linking so the property does not jump; Reset Offset sets it to 0.");
  const auto add = b.input_value(GraphSocketType::boolean, "Add", false, "Add the track to the incoming value instead of replacing it.");
  const auto tracked = b.add_typed(track, offset);
  // A lost or excluded frame keeps the incoming value.
  return b.finish(b.op(K::select, valid, b.op(K::select, add, b.add_typed(b.value(), tracked), tracked), b.value()));
}

std::span<const NodePresetSpec> node_preset_specs() noexcept {
  using W = NodePresetWiring; using T = NodePresetTarget;
  static constexpr std::array<NodePresetSpec, 22> specs{{
      {{"wiggle", "Random", "Wiggle"}}, {{"jitter", "Random", "Jitter"}},
      {{"random_step", "Random", "Random Step"}}, {{"smooth_noise", "Random", "Smooth Noise"}},
      {{"sine", "Oscillate", "Sine Wave"}}, {{"square", "Oscillate", "Square Pulse"}},
      {{"sawtooth", "Oscillate", "Sawtooth"}}, {{"triangle", "Oscillate", "Triangle"}},
      {{"clamp", "Shape", "Clamp"}}, {{"snap", "Shape", "Snap to Grid"}},
      {{"remap", "Shape", "Remap"}, W::curve}, {{"offset_scale", "Shape", "Offset & Scale"}},
      {{"delay", "Time", "Delay"}, W::time}, {{"loop", "Time", "Loop"}, W::time},
      {{"ping_pong", "Time", "Ping-Pong"}, W::time}, {{"hold", "Time", "Hold Frames"}, W::time},
      {{"field_driven", "Drive", "Field Driven"}, W::field}, {{"audio_reactive", "Drive", "Audio Reactive"}, W::field},
      {{"stick_surface", "Drive", "Stick to Surface"}, W::surface, T::position},
      {{"roll", "Drive", "Roll on Surface"}, W::roll, T::position},
      {{"counter", "Text", "Number Counter"}, W::counter, T::text},
      {{"timecode", "Text", "Timecode Burn-in"}, W::timecode, T::text},
  }};
  return specs;
}
const NodePresetSpec* find_node_preset_spec(std::string_view id) noexcept {
  const auto specs = node_preset_specs();
  const auto at = std::ranges::find_if(specs, [&](const auto& spec) { return spec.preset.id == id; });
  return at == specs.end() ? nullptr : &*at;
}
std::string node_preset_definition_id(std::string_view preset, bool vector) { return version(preset, vector); }
std::optional<NodeGraphTag> build_node_preset(std::string_view id, bool vector) {
  const auto* at = find_node_preset_spec(id);
  if (!at) return {};
  const std::string name(at->preset.name);
  if (at->wiring == NodePresetWiring::field) return driven(id, name, vector);
  if (at->wiring == NodePresetWiring::surface) return stick(name, vector);
  if (at->wiring == NodePresetWiring::counter) return counter(name);
  if (at->wiring == NodePresetWiring::roll) return roll(name);
  if (at->wiring == NodePresetWiring::timecode) return timecode(name);
  if (at->preset.category == "Random") return random(id, name, vector);
  if (at->preset.category == "Oscillate") return oscillator(id, name, vector);
  if (at->preset.category == "Shape") return shape(id, name, vector);
  return time_shift(id, name, vector);
}
} // namespace vecto::core
