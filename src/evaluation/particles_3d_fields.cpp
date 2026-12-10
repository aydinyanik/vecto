#include "particles_3d_fields.hpp"
#include "effector_field_evaluator.hpp"
#include "scalar_noise_evaluator.hpp"
#include "particles_3d_shape_source.hpp"
#include "spatial_field_sampler.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/spline_3d.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

// Program words, read by field.comp. Word 0 is the op count; ops follow, each with:
//   0 stride, 1 code, 2 Value mode, 3 blend, 4 strength, 5 low, 6 high, 7 input low, 8 input high,
//   9 layer remap knots. Remap ops carry their knots from word 10. Source ops continue:
//   10 source, 11 invert, 12 Field remap knots, 13-15 parameters, 16-27 world to local or noise
//   domain, 28-30 size or property origin, 31 noise record offset, and their knots from word 32.
//   Path sources: 13 radius, 14-15 trim as fractions of the path, 16-27 world to the table's frame
//   with height as Z, 28 Closed, 29 table offset (patched by the renderer), 30 Along knots, which
//   follow the Field remap's.
// Noise records follow the ops, in the layout of turbulence.glsl.
namespace vecto::core {
namespace {
constexpr std::uint32_t kOpSource = 0, kOpBegin = 1, kOpEnd = 2, kOpMath = 3, kOpRemap = 4, kOpRescale = 5,
    kOpClamp = 6, kOpInvert = 7;
constexpr std::uint32_t kSourceLinear = 0, kSourceRadial = 1, kSourceEllipse = 2, kSourceRectangle = 3,
    kSourceNoise = 4, kSourceRandom = 5, kSourceProperty = 6, kSourceConstant = 7, kSourcePath = 8;
constexpr std::size_t kMaximumProgramDepth = 8;
constexpr std::size_t kNoiseRecordWords = 108;
constexpr std::size_t kFieldPathBytes = 64U * 1024U * 1024U; // The simulation input limit.

std::uint32_t word(float value) { return std::bit_cast<std::uint32_t>(value); }

std::array<float,28> noise_family_settings(const ScalarNoiseSettings& n) {
  return {float(n.cellular_output), float(n.cellular_metric), float(n.minkowski_exponent),
      float(n.cellular_smoothness), float(n.box_softness), float(n.spot_density),
      float(n.spot_radius), float(n.spot_softness), float(n.ripple_spacing),
      float(n.ripple_damping), float(n.ripple_phase), 0,
      float(n.gabor_bandwidth), float(n.gabor_frequency), float(n.gabor_anisotropy), float(n.gabor_angle),
      float(n.phasor_normalization), float(n.phasor_phase), float(n.scratch_width), float(n.scratch_waviness),
      float(n.scratch_density), float(n.stone_distortion), float(n.wave_frequency), float(n.wave_frequency_variation),
      float(n.wave_angle), float(n.wave_angle_variation), float(n.wave_phase), 0};
}

void put_knots(std::vector<std::uint32_t>& words, const std::vector<SplineProfilePoint>& profile) {
  for (const auto& point : profile) {
    for (const double value : {point.position, point.value, point.in_handle.x, point.in_handle.y,
             point.out_handle.x, point.out_handle.y})
      words.push_back(word(float(value)));
  }
}

// The attribute code field.comp reads, or nothing for one GPU particles do not carry.
std::optional<std::uint32_t> property_code(ParticleFieldAttribute attribute) {
  switch (attribute) {
    case ParticleFieldAttribute::age: return 0;
    case ParticleFieldAttribute::normalized_age: return 1;
    case ParticleFieldAttribute::lifetime: return 2;
    case ParticleFieldAttribute::remaining_life: return 3;
    case ParticleFieldAttribute::position: return 4;
    case ParticleFieldAttribute::velocity: return 5;
    case ParticleFieldAttribute::stable_random: return 6;
    default: return std::nullopt;
  }
}

struct ProgramBuilder final {
  const Document& document;
  std::span<const FieldAssignment> layers;
  SpatialPoint origin;
  double seconds{};
  double units{100};
  double frame{};
  std::unordered_map<std::string, std::shared_ptr<const Particle3DPath>>* field_paths{};
  std::vector<std::uint32_t> ops{};
  std::vector<std::uint32_t> records{};
  std::vector<std::pair<std::uint32_t, std::shared_ptr<const Particle3DPath>>> paths{};
  std::vector<std::size_t> noise_words{}; // Op words holding a record offset, patched at the end.
  std::uint32_t count{};
  std::size_t depth{};
  // Shading programs (shader-graph.md 6.6): Noise sources leave their settings here for the
  // shader pool instead of a record after the ops, and sources a surface cannot read are 0.
  bool shading{};
  // A shading program for flat particles: Random and Particle Property read the particle.
  bool shading_particles{};
  std::vector<std::pair<std::size_t, ScalarNoiseSettings>> shading_noises{};

  void header(std::size_t at, std::uint32_t code, const FieldAssignment* layer, std::size_t words) {
    ops.resize(at + words);
    ops[at] = std::uint32_t(words);
    ops[at + 1] = code;
    ops[at + 4] = word(1.f);
    if (layer) {
      ops[at + 2] = layer->mode == FieldLayerMode::value ? 1U : 0U;
      ops[at + 3] = std::uint32_t(layer->blend_mode);
      ops[at + 4] = word(float(layer->strength));
      ops[at + 5] = word(float(layer->low));
      ops[at + 6] = word(float(layer->high));
      ops[at + 7] = word(float(layer->input_low));
      ops[at + 8] = word(float(layer->input_high));
    }
    ++count;
  }

  // Row `r` of an affine map of stable-origin-relative positions, probed at the origin.
  template <class Map> void put_affine(std::size_t at, const Map& map) {
    const auto o = map(origin);
    const auto x = map({origin.x + 1, origin.y, origin.z});
    const auto y = map({origin.x, origin.y + 1, origin.z});
    const auto z = map({origin.x, origin.y, origin.z + 1});
    const std::array<float,12> rows{float(x.x - o.x), float(y.x - o.x), float(z.x - o.x), float(o.x),
        float(x.y - o.y), float(y.y - o.y), float(z.y - o.y), float(o.y),
        float(x.z - o.z), float(y.z - o.z), float(z.z - o.z), float(o.z)};
    for (std::size_t i = 0; i < rows.size(); ++i) ops[at + 16 + i] = word(rows[i]);
  }

  void source(const FieldAssignment& layer) {
    if (layer.mode == FieldLayerMode::value && layer.value_type != FieldValueType::scalar) return;
    const auto* field = document.find_field(layer.field_id);
    if (!field || !field->enabled) return;
    if (shading ? !shading_field_reads(*field) : !particle_3d_field_support(*field).empty()) return;
    const auto at = ops.size();
    header(at, kOpSource, &layer, 32);
    if (shading && !shading_particles &&
        (field->kind == FieldKind::random || field->kind == FieldKind::particle_property)) {
      // A surface has no particle identity.
      ops[at + 10] = kSourceConstant;
      ops[at + 13] = word(0.f);
      return;
    }
    ops[at + 11] = field->invert ? 1U : 0U;
    if (field->remap.size() >= 2) ops[at + 12] = std::uint32_t(field->remap.size());
    ops[at + 28] = word(float(field->size.x));
    ops[at + 29] = word(float(field->size.y));
    ops[at + 30] = word(float(field->depth));

    switch (field->kind) {
      case FieldKind::path: path_source(at, *field); break;
      case FieldKind::linear: ops[at + 10] = kSourceLinear; break;
      case FieldKind::radial: ops[at + 10] = kSourceRadial; break;
      case FieldKind::ellipse: ops[at + 10] = kSourceEllipse; break;
      case FieldKind::rectangle: ops[at + 10] = kSourceRectangle; break;
      case FieldKind::noise: ops[at + 10] = kSourceNoise; break;
      case FieldKind::random:
        ops[at + 10] = kSourceRandom;
        ops[at + 13] = std::uint32_t(field->random_seed);
        break;
      case FieldKind::particle_property:
        ops[at + 10] = kSourceProperty;
        ops[at + 13] = *property_code(field->population.attribute);
        // X, Y and Z index the vector in field.comp; anything else reads its length.
        switch (field->population.component) {
          case ParticleFieldComponent::x: ops[at + 14] = 0; break;
          case ParticleFieldComponent::y: ops[at + 14] = 1; break;
          case ParticleFieldComponent::z: ops[at + 14] = 2; break;
          default: ops[at + 14] = 3; break;
        }
        ops[at + 16] = word(float(field->population.input_low));
        ops[at + 17] = word(float(field->population.input_high));
        ops[at + 18] = word(float(units));
        ops[at + 28] = word(float(origin.x));
        ops[at + 29] = word(float(origin.y));
        ops[at + 30] = word(float(origin.z));
        break;
      default:
        ops[at + 10] = kSourceConstant;
        ops[at + 13] = word(float(field_time_value(field->time, seconds)));
        break;
    }

    if (spatial_field_has_shape(field->kind) || field->kind == FieldKind::noise) {
      const auto* board = document.owning_artboard(field->id);
      const auto world = spatial_world(document, field->id);
      const auto placement = world ? spatial_field_frame(*world, board ? affine_from(board->transform) : AffineTransform{})
                               : std::nullopt;
      if (!placement) {
        // A singular placement reads zero, like the CPU sampler.
        ops[at + 10] = kSourceConstant;
        ops[at + 13] = word(0.f);
        ops[at + 11] = 0;
        ops[at + 12] = 0;
      } else if (field->kind == FieldKind::noise) {
        put_affine(at, [&](SpatialPoint point) { return spatial_noise_domain(*field, *placement, placement->to_local.map(point)); });
        auto noise = field->noise;
        normalize_sampled_noise(noise);
        if (shading) {
          shading_noises.emplace_back(at + 31, noise);
          if (ops[at + 12]) put_knots(ops, field->remap);
          ops[at] = std::uint32_t(ops.size() - at);
          return;
        }
        Particle3DForce record;
        particle_3d_noise_record(noise, seconds, record);
        // Field Noise reads the signal directly: non-zero word 26 skips Force centering.
        record.evolution[2] = 1;
        ops[at + 31] = std::uint32_t(records.size());
        noise_words.push_back(at + 31);
        const auto start = records.size();
        records.resize(start + kNoiseRecordWords + 2);
        std::memcpy(records.data() + start, &record, kNoiseRecordWords * sizeof(std::uint32_t));
        records[start + 108] = std::uint32_t(kNoiseRecordWords + 2 + record.remap.size() * 6);
        records[start + 109] = std::uint32_t(record.remap.size());
        for (const auto& knot : record.remap)
          for (const float value : knot) records.push_back(word(value));
      } else {
        put_affine(at, [&](SpatialPoint point) { return placement->to_local.map(point); });
      }
    }
    if (ops[at + 12]) put_knots(ops, field->remap);
    if (ops[at + 10] == kSourcePath) put_knots(ops, field->path_along_remap);
    ops[at] = std::uint32_t(ops.size() - at);
  }

  void scope(const std::optional<Uuid>& parent) {
    for (const auto& layer : layers) {
      if (layer.parent_id != parent || !layer.enabled) continue;
      const auto at = ops.size();
      switch (layer.kind) {
        case FieldLayerKind::source: source(layer); break;
        case FieldLayerKind::group:
          if (depth + 1 >= kMaximumProgramDepth) break;
          header(at, kOpBegin, &layer, 10);
          ++depth;
          scope(layer.id);
          --depth;
          header(ops.size(), kOpEnd, &layer, 10);
          break;
        case FieldLayerKind::math: header(at, kOpMath, &layer, 10); break;
        case FieldLayerKind::rescale: header(at, kOpRescale, &layer, 10); break;
        case FieldLayerKind::clamp: header(at, kOpClamp, &layer, 10); break;
        case FieldLayerKind::invert: header(at, kOpInvert, &layer, 10); break;
        case FieldLayerKind::remap:
          if (layer.remap.size() < 2) break;
          header(at, kOpRemap, &layer, 10);
          ops[at + 9] = std::uint32_t(layer.remap.size());
          put_knots(ops, layer.remap);
          ops[at] = std::uint32_t(ops.size() - at);
          break;
        case FieldLayerKind::echo: break; // Needs history; see particle_3d_field_support.
      }
    }
  }

  // The curve as a table in its own frame: a rigid move or an animated pose changes only the
  // program's matrix, so the table stays shared. Scale is baked in, since Radius and the 2D
  // reference measure Field-local units. An unreadable curve reads as zero, as on the CPU.
  void path_source(std::size_t at, const FieldIntent& field) {
    ops[at + 10] = kSourceConstant;
    ops[at + 13] = word(0.f);
    const auto world = document.world_matrix(field.id);
    if (!field.path_reference || !world) return;
    const auto placement = spatial_path_frame(document, *field.path_reference, *world);
    if (!placement) return;
    // The stretch of the plane-to-Field map, from its polar decomposition.
    const auto& map = placement->field_from_plane;
    const double xx = map.a * map.a + map.b * map.b, xy = map.a * map.c + map.b * map.d, yy = map.c * map.c + map.d * map.d;
    const double root = std::sqrt(std::max(0., xx * yy - xy * xy)), span = std::sqrt(xx + yy + 2 * root);
    if (!(span > 0)) return;
    const std::array<double, 4> stretch{(xx + root) / span, xy / span, xy / span, (yy + root) / span};
    // A 3D Spline off its plane has no inside, so Closed does not apply: it reads as its curve.
    const auto* spline = document.splines_3d.find(*field.path_reference);
    const bool closed = field.path_closed && !(spline && !spline_3d_flat(*spline));
    auto& table = (*field_paths)[field.id.text()];
    table = particle_3d_field_path_source(document, *field.path_reference, stretch, placement->depth, closed, table,
        kFieldPathBytes, {nullptr, nullptr, frame});
    if (!table) return;
    ops[at + 10] = kSourcePath;
    ops[at + 13] = word(float(field.path_radius));
    ops[at + 14] = word(float(field.path_start - field.path_offset));
    ops[at + 15] = word(float(field.path_end - field.path_offset));
    put_affine(at, [&](SpatialPoint point) {
      const auto q = placement->plane_from_world.map(point);
      return SpatialPoint{stretch[0] * q.x + stretch[1] * q.y, stretch[2] * q.x + stretch[3] * q.y, q.z};
    });
    ops[at + 28] = closed ? 1U : 0U;
    ops[at + 29] = 0U;
    ops[at + 30] = std::uint32_t(field.path_along_remap.size());
    paths.push_back({std::uint32_t(at + 29 + 1), table}); // Past the program's op count.
  }
  [[nodiscard]] std::vector<std::uint32_t> finish() {
    const auto offset = std::uint32_t(ops.size() + 1);
    for (const auto at : noise_words) ops[at] += offset;
    std::vector<std::uint32_t> words;
    words.reserve(1 + ops.size() + records.size());
    words.push_back(count);
    words.insert(words.end(), ops.begin(), ops.end());
    words.insert(words.end(), records.begin(), records.end());
    return words;
  }
};
} // namespace

std::string_view particle_3d_field_support(const FieldIntent& field) noexcept {
  switch (field.kind) {
    case FieldKind::linear: case FieldKind::radial: case FieldKind::ellipse: case FieldKind::rectangle:
    case FieldKind::noise: case FieldKind::random:
      return {};
    case FieldKind::time:
      if (field.time.stagger != 0 || !field.fields.empty())
        return "A Time Field that varies per particle is disabled for 3D particles.";
      return {};
    case FieldKind::particle_property:
      if (!property_code(field.population.attribute))
        return "3D particles do not carry this Particle Property attribute, so this layer is disabled.";
      return {};
    case FieldKind::sound:
      return "Sound Fields are not available to 3D particles yet, so this layer is disabled.";
    case FieldKind::image: case FieldKind::paint: case FieldKind::color_range: case FieldKind::optical_flow: case FieldKind::depth_ai:
    case FieldKind::object: case FieldKind::curvature:
      return "This Field needs a mapped texture, which 3D particles do not read yet, so this layer is disabled.";
    case FieldKind::path:
      return {};
    default:
      return "This Field depends on data 3D particles do not have, so this layer is disabled.";
  }
}

bool shading_field_reads(const FieldIntent& field) noexcept {
  switch (field.kind) {
    case FieldKind::linear: case FieldKind::radial: case FieldKind::ellipse: case FieldKind::rectangle:
    case FieldKind::noise: case FieldKind::random: case FieldKind::particle_property:
      return true;
    case FieldKind::time:
      return field.time.stagger == 0 && field.fields.empty();
    default:
      return false;
  }
}

std::string_view shading_field_warning(const FieldIntent& field) noexcept {
  switch (field.kind) {
    case FieldKind::linear: case FieldKind::radial: case FieldKind::ellipse: case FieldKind::rectangle:
    case FieldKind::noise: case FieldKind::random: case FieldKind::particle_property:
      return {};
    case FieldKind::time:
      if (field.time.stagger != 0 || !field.fields.empty())
        return "A Time Field that varies per item or holds Fields is not read while shading, so this Sample Field reads 0.";
      return {};
    case FieldKind::path:
      return "Path Fields are not read while shading yet, so this Sample Field reads 0.";
    case FieldKind::image: case FieldKind::paint: case FieldKind::color_range: case FieldKind::optical_flow:
    case FieldKind::depth_ai: case FieldKind::object: case FieldKind::curvature:
      return "This Field needs a mapped texture, which Material graphs do not read yet, so this Sample Field reads 0.";
    default:
      return "This Field depends on data a surface does not have, so this Sample Field reads 0.";
  }
}

std::vector<float> shader_noise_record(const ScalarNoiseSettings& noise, double seconds) {
  Particle3DForce packed;
  particle_3d_noise_record(noise, seconds, packed);
  const auto seed = std::bit_cast<std::uint32_t>(noise.seed);
  std::vector<float> record{packed.noise[0], packed.noise[1], packed.noise[2], packed.noise[3],
      packed.signal[0], packed.signal[1], packed.signal[2], noise.use_w ? 1.f : 0.f,
      float(seed & 0xffffU), float(seed >> 16U), float(packed.remap.size()), packed.evolution[0]};
  record.insert(record.end(), packed.shape.begin(), packed.shape.end());
  record.insert(record.end(), packed.family_settings.begin(), packed.family_settings.end());
  for (const auto& knot : packed.remap) record.insert(record.end(), knot.begin(), knot.end());
  record.resize((record.size() + 3) / 4 * 4, 0.f);
  return record;
}

ShadingFieldProgram compile_shading_field(const Document& document, std::span<const FieldAssignment> layers,
    double seconds, double frame, const ShadingParticleFrame* particles) {
  ShadingFieldProgram program;
  ProgramBuilder builder{document, layers, particles ? particles->origin : SpatialPoint{}, seconds,
      particles ? particles->units : 100., frame};
  builder.shading = true;
  builder.shading_particles = particles != nullptr;
  builder.scope(std::nullopt);
  if (!builder.count) return program;
  program.words = builder.finish();
  // Word 0 of the program is the op count, so op word `at` is program word at + 1.
  for (const auto& [at, noise] : builder.shading_noises)
    program.noises.emplace_back(std::uint32_t(at + 1), shader_noise_record(noise, seconds));
  return program;
}

void particle_3d_noise_record(const ScalarNoiseSettings& n, double seconds, Particle3DForce& value) {
  value.family_settings = noise_family_settings(n);
  const auto shape = scalar_noise_shape(scalar_noise_domain(n));
  value.shape = {float(shape[0]), float(shape[1]), float(shape[2]), float(shape[3])};
  if (!identity_noise_profile(n.remap)) {
    for (const auto& p : n.remap) {
      value.remap.push_back({float(p.position), float(p.value), float(p.in_handle.x),
          float(p.in_handle.y), float(p.out_handle.x), float(p.out_handle.y)});
    }
  }
  value.noise = {float(n.frequency), float(n.offset_x), float(n.offset_y), float(n.contrast)};
  value.signal = {float(n.family), float(n.octaves), float(n.roughness)};
  value.noise_seed = std::uint32_t(n.seed);
  value.evolution = {float(std::clamp(n.w + (n.use_w ? n.speed * seconds : 0.), -1e6, 1e6)),
      float(n.use_w), 0, 0};
}

Particle3DFieldCompiler::Particle3DFieldCompiler(const Document& document, const Uuid& system) : document_(document) {
  board_ = document.owning_artboard(system);
  if (board_) {
    const auto* world = document.physics.physics_world(board_->id);
    units_ = world ? world->units_per_meter : 100.;
  }
}

Particle3DFieldCompiler::Stack& Particle3DFieldCompiler::prepare(const Uuid& owner, std::string_view channel) {
  auto [found, created] = stacks_.try_emplace(owner.text() + std::string(channel));
  auto& stack = found->second;
  if (!created) return stack;
  const auto* layers = field_layers(document_, owner);
  if (!layers) return stack;
  const auto prefix = std::string("field.layer.");
  const auto usable = [](const AnimationTrack& track) { return track.enabled && !track.keys.empty(); };
  for (const auto& track : document_.raw_only_animation_tracks())
    if (track.owner == owner && usable(track) && track.property.starts_with(prefix)) stack.tracks.push_back(&track);
  for (const auto& layer : field_layers_for_target(*layers, channel)) {
    if (layer.kind != FieldLayerKind::source) continue;
    const auto* field = document_.find_field(layer.field_id);
    if (!field) continue;
    for (const auto& track : document_.raw_only_animation_tracks())
      if (track.owner == field->id && usable(track)) stack.tracks.push_back(&track);
    for (auto id = document_.parent_of(field->id); id; id = document_.parent_of(*id))
      for (const auto& track : document_.raw_only_animation_tracks())
        if (track.owner == *id && usable(track) &&
            (track.property.starts_with("transform.") || track.property.starts_with("spatial.")))
          stack.tracks.push_back(&track);
    const auto evolves = [](const ScalarNoiseSettings& noise) {
      return noise.use_w && noise.speed != 0;
    };
    // A Path Field also follows its curve: edits inside it, and its placement through any parent.
    if (field->kind == FieldKind::path && field->path_reference) {
      auto owners = particle_3d_shape_owners(document_, *field->path_reference);
      owners.push_back(*field->path_reference);
      for (const auto& id : owners)
        for (const auto& track : document_.raw_only_animation_tracks())
          if (track.owner == id && usable(track)) stack.tracks.push_back(&track);
      for (auto id = document_.parent_of(*field->path_reference); id; id = document_.parent_of(*id))
        for (const auto& track : document_.raw_only_animation_tracks())
          if (track.owner == *id && usable(track) &&
              (track.property.starts_with("transform.") || track.property.starts_with("spatial.")))
            stack.tracks.push_back(&track);
    }
    stack.animated = stack.animated || field->kind == FieldKind::time ||
        (field->kind == FieldKind::noise && evolves(field->noise));
  }
  stack.animated = stack.animated || !stack.tracks.empty();
  return stack;
}

std::uint32_t Particle3DFieldCompiler::empty_program(Particle3DCoordinateFrame& step) {
  static const auto words = std::make_shared<const std::vector<std::uint32_t>>(std::vector<std::uint32_t>{0U});
  auto& programs = step.fields.edit().programs;
  const auto same = std::ranges::find_if(programs, [&](const Particle3DFieldProgram& program) {
    return program.words == words;
  });
  if (same != programs.end()) return std::uint32_t(same - programs.begin()) + 1;
  programs.push_back({words, {}});
  return std::uint32_t(programs.size());
}
std::uint32_t Particle3DFieldCompiler::compile(const Uuid& owner, std::string_view channel, SpatialPoint origin,
    double frame, Particle3DCoordinateFrame& step) {
  auto& stack = prepare(owner, channel);
  if (!stack.compiled || stack.animated) {
    if (!stack.tracks.empty()) {
      std::vector<AnimationSample> samples;
      std::vector<Uuid> changed;
      for (const auto* track : stack.tracks) {
        if (const auto value = sample_track(*track, frame)) {
          samples.push_back({track->id, track->owner, track->property, *value});
          changed.push_back(track->owner);
        }
      }
      if (!placed_) placed_ = document_;
      apply_animation_samples(*placed_, samples, document_.mutation_revision(), changed);
    }
    const auto& source = stack.tracks.empty() ? document_ : *placed_;
    const auto fps = board_ ? board_->timeline.fps : 60.;
    std::vector<std::uint32_t> words;
    std::vector<std::pair<std::uint32_t, std::shared_ptr<const Particle3DPath>>> paths;
    if (const auto* layers = field_layers(source, owner)) {
      const auto targeted = field_layers_for_target(*layers, channel);
      ProgramBuilder builder{source, targeted, origin, frame / fps, units_, frame, &field_paths_};
      builder.scope(std::nullopt);
      if (builder.count) words = builder.finish();
      paths = std::move(builder.paths);
    }
    if (!stack.words || *stack.words != words || stack.paths != paths) {
      stack.words = std::make_shared<const std::vector<std::uint32_t>>(std::move(words));
      stack.paths = std::move(paths);
    }
    stack.compiled = true;
  }
  if (stack.words->empty()) return 0;
  auto& programs = step.fields.edit().programs;
  const auto same = std::ranges::find_if(programs, [&](const Particle3DFieldProgram& program) {
    return program.words == stack.words;
  });
  if (same != programs.end()) return std::uint32_t(same - programs.begin()) + 1;
  programs.push_back({stack.words, stack.paths});
  return std::uint32_t(programs.size());
}
} // namespace vecto::core
