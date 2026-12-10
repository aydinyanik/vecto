#include "audio_probe_sampler.hpp"
#include "audio_probe_curve.hpp"
#include "curve_reference.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/video_time_map.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace vecto::core {
bool audio_field_point_supported(FieldKind kind) noexcept {
  // These require a consumer population/index/selection, not a spatial probe.
  return kind != FieldKind::particle_property && kind != FieldKind::automata_data &&
      kind != FieldKind::selection_set && kind != FieldKind::index;
}
namespace {
double canonical_frame(double frame) {
  // A control endpoint can be formed as f + step or directly from its sample
  // index. Repair only floating-point noise at an integer frame so Stepped
  // samples and mode keys choose the same side of the boundary either way.
  const auto nearest = std::round(frame);
  const auto tolerance = 16. * std::numeric_limits<double>::epsilon() * std::max(1., std::abs(frame));
  return std::abs(frame - nearest) <= tolerance ? nearest : frame;
}
double amplitude(double db) {
  db = std::clamp(db, kAudioGainFloor, 24.);
  return db <= kAudioGainFloor ? 0. : std::pow(10., db / 20.);
}
template<class T> T sample(const AnimationTrack* track, double frame, T base) {
  if (track && track->enabled)
    if (const auto value = sample_track(*track, frame)) if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
// A Curve Probe's animated settings, looked up once per sampler: the borrowed
// authored document is immutable, and block-rate sampling reads them per value.
struct ProbeTracks final {
  const AnimationTrack *start{}, *end{}, *offset{}, *laps{};
  const AnimationTrack *direction{}, *timing{}, *laps_per{}, *interpolation{};
};
ProbeTracks probe_tracks(const Document& d, const Uuid& owner, const Uuid& probe) {
  const auto find = [&](std::string_view member) {
    return d.find_raw_only_animation_track(owner, audio_probe_address(probe, member));
  };
  return {find("start"), find("end"), find("offset"), find("laps"),
          find("direction"), find("timing"), find("laps_per"), find("interpolation")};
}
std::string unavailable(const Document& d, const std::vector<FieldAssignment>& layers, unsigned depth = 0) {
  if (depth > 32) return "Audio FX Field dependency cycle or nesting limit";
  for (const auto& layer : layers) {
    if (!layer.enabled || layer.kind != FieldLayerKind::source) continue;
    const auto* field = d.find_field(layer.field_id);
    if (!field) return "Audio FX Field source is missing";
    if (!field->enabled) continue;
    if (!audio_field_point_supported(field->kind)) return "Audio FX Field has no CPU point sampler";
    // These sources require published CPU media. Paint layers are already CPU-resident.
    if (field->kind == FieldKind::sound || field->kind == FieldKind::optical_flow || field->kind == FieldKind::depth_ai ||
        ((field->kind == FieldKind::image || field->kind == FieldKind::color_range) &&
         (!field->image_reference || !d.raster.find_paint_layer(*field->image_reference))))
      return "Audio FX Field CPU media data is unavailable";
    if (field->kind == FieldKind::time)
      if (auto warning = unavailable(d, field->fields, depth + 1); !warning.empty()) return warning;
  }
  return {};
}
struct ProbeCurveTable final {
  geometry::ArcLengthTable table;
  std::string warning;
};
ProbeCurveTable evaluate_probe_curve(const Document& authored, const Document& sampled, double frame,
                                     const Uuid& curve) {
  EvalDiagnostics diagnostics;
  EvalContext eval;
  eval.authored = &authored; eval.sampled = &sampled; eval.frame = frame; eval.diagnostics = &diagnostics;
  ProbeCurveTable result;
  if (const auto path = evaluated_curve_reference(eval, sampled, curve))
    result.table = geometry::build_arc_length_table(*path, EvaluationQuality::preview);
  result.warning = diagnostics.warning();
  return result;
}
}
struct AudioProbeFrames::Impl final {
  struct Curve final {
    std::once_flag once;
    ProbeCurveTable result;
  };
  struct Frame final {
    std::once_flag once;
    std::shared_ptr<const FrameDocument> document;
    std::mutex mutex;
    std::unordered_map<Uuid, std::shared_ptr<Curve>> curves;
  };
  explicit Impl(const Document& document) : authored(document) {}
  const Document& authored;
  std::mutex mutex;
  std::map<double, std::shared_ptr<Frame>> frames;
  std::shared_ptr<Frame> frame(double at) {
    std::shared_ptr<Frame> entry;
    {
      const std::scoped_lock lock(mutex);
      auto& slot = frames[at];
      if (!slot) slot = std::make_shared<Frame>();
      entry = slot;
    }
    std::call_once(entry->once, [&] {
      entry->document = std::make_shared<const FrameDocument>(sampled_document_at_frame(authored, at, 0, {}));
    });
    return entry;
  }
  const ProbeCurveTable& curve(Frame& sampled, double at, const Uuid& id) {
    std::shared_ptr<Curve> entry;
    {
      const std::scoped_lock lock(sampled.mutex);
      auto& slot = sampled.curves[id];
      if (!slot) slot = std::make_shared<Curve>();
      entry = slot;
    }
    std::call_once(entry->once, [&] {
      entry->result = evaluate_probe_curve(authored, sampled.document->document(), at, id);
    });
    return entry->result;
  }
};
AudioProbeFrames::AudioProbeFrames(const Document& document)
    : impl_(std::make_unique<Impl>(document)) {}
AudioProbeFrames::~AudioProbeFrames() = default;
struct AudioProbeSampler::Impl final {
  struct Prepared final {
    // Samplers and beat sources borrow intents; keep their sampled frame alive.
    std::shared_ptr<const FrameDocument> document;
    std::shared_ptr<AudioProbeFrames::Impl::Frame> shared;
    std::vector<AudioProbeCurve> curves;
    std::map<std::string, FieldStackSampler, std::less<>> effects;
    std::string diagnostic;
  };
  struct Mix final {
    std::vector<int> modes;
    unsigned mask{};
    std::array<std::vector<FieldLayerProgram>, 4> programs;
    std::array<FieldLayerProgram::HistoryPlan, 4> plans;
  };
  const Document& document;
  Uuid owner, tag;
  double start{}, end{}, fps{};
  std::shared_ptr<AudioProbeFrames> shared;
  std::map<double, std::shared_ptr<Prepared>> frames;
  std::shared_ptr<Prepared> mix_a, mix_b;
  std::map<std::string, Mix, std::less<>> mixes;
  std::vector<Point> sample_points{};
  std::vector<int> sample_modes{};
  std::vector<ProbeTracks> resolved_tracks{};
  bool tracks_resolved{};
  const ProbeTracks& tracks(std::size_t index) {
    if (!tracks_resolved) {
      for (const auto& probe : audio_probes(document, owner))
        resolved_tracks.push_back(probe_tracks(document, owner, probe.id));
      tracks_resolved = true;
    }
    return resolved_tracks[index];
  }
  std::shared_ptr<Prepared> prepare(double frame) {
    if (const auto found = frames.find(frame); found != frames.end()) return found->second;
    auto result = std::make_shared<Prepared>();
    if (shared) {
      result->shared = shared->impl_->frame(frame);
      result->document = result->shared->document;
    } else {
      result->document = std::make_shared<const FrameDocument>(sampled_document_at_frame(document, frame, 0, {}));
    }
    const auto& d = result->document->document();
    EvalDiagnostics diagnostics;
    EvalContext eval;
    eval.authored = &document; eval.sampled = &d; eval.frame = frame; eval.diagnostics = &diagnostics;
    for (const auto& probe : audio_probes(d, owner)) {
      auto& curve = result->curves.emplace_back();
      curve.prepare_beats(d, probe.beat_source.value_or(owner));
      if (!probe.curve) curve.diagnostic = "No Audio FX probe curve assigned";
      else if (!audio_probe_curve(d, *probe.curve)) curve.diagnostic = "Audio FX probe requires a single-contour curve, Line or Circle";
      else {
        // Clips sharing a preparation evaluate each probe curve once per frame.
        const auto evaluated = shared ? std::optional<ProbeCurveTable>{} :
            std::optional<ProbeCurveTable>{evaluate_probe_curve(document, d, frame, *probe.curve)};
        const auto& table = shared ? shared->impl_->curve(*result->shared, frame, *probe.curve) : *evaluated;
        if (!table.warning.empty()) diagnostics.report(table.warning);
        curve.curve = table.table;
        curve.valid = curve.curve.contours.size() == 1 && curve.curve.contours[0].length > 1e-9;
        if (!curve.valid) curve.diagnostic = "Audio FX probe curve is empty, degenerate or has multiple contours";
      }
    }
    if (!result->curves.empty()) if (const auto* definition = audio_fx_definition(d, tag)) {
      for (const auto& effect : definition->audio_fx->effects) {
        if (effect.fields.empty()) continue;
        for (const auto& parameter : audio_fx_numbers(effect.kind)) {
          auto layers = field_layers_for_target(effect.fields, parameter.member);
          if (layers.empty()) continue;
          for (auto& layer : layers) layer.point_sampling = FieldPointSampling::per_point;
          if (auto warning = unavailable(d, layers); !warning.empty()) {
            result->diagnostic = std::move(warning); continue;
          }
          auto sampler = prepare_field_stack_sampler(eval, d, {}, layers);
          if (!sampler) { result->diagnostic = "Audio FX Field CPU data is unavailable; parameter modulation disabled"; continue; }
          result->effects.emplace(effect.id.text() + "." + std::string(parameter.member), std::move(sampler));
        }
      }
    }
    if (const auto warning = diagnostics.warning(); !warning.empty()) result->diagnostic = warning;
    // Adjacent ramp endpoints can cross a frame boundary. Retain one extra frame
    // so recomputing a block after a partition never changes its prepared inputs.
    if (frames.size() == 3) {
      const auto farthest = std::ranges::max_element(frames, {}, [&](const auto& item) { return std::abs(item.first - frame); });
      frames.erase(farthest);
    }
    frames.emplace(frame, result);
    return result;
  }
  AudioProbeStatus position(double frame, std::size_t index, const Prepared& first, const Prepared& second) {
    AudioProbeStatus result;
    result.clip_start_seconds = start; result.clip_end_seconds = end;
    const auto probes = audio_probes(document, owner);
    if (index >= probes.size() || index >= first.curves.size() || index >= second.curves.size()) {
      result.diagnostic = "Audio FX Curve Probe is unavailable"; return result;
    }
    const auto& a = first.curves[index]; const auto& b = second.curves[index];
    result.diagnostic = !a.diagnostic.empty() ? a.diagnostic : b.diagnostic;
    if (!a.valid || !b.valid || !(end > start)) return result;
    auto probe = probes[index];
    const auto& animated = tracks(index);
    probe.start = std::clamp(sample(animated.start, frame, probe.start), 0., 1.);
    probe.end = std::clamp(sample(animated.end, frame, probe.end), 0., 1.);
    probe.offset = std::clamp(sample(animated.offset, frame, probe.offset), -1e6, 1e6);
    probe.laps = std::clamp(sample(animated.laps, frame, probe.laps), kAudioProbeMinLaps, kAudioProbeMaxLaps);
    const auto direction = sample(animated.direction, frame, static_cast<std::int64_t>(probe.direction));
    const auto timing = sample(animated.timing, frame, static_cast<std::int64_t>(probe.timing));
    const auto unit = static_cast<AudioProbeLapsPer>(sample(animated.laps_per, frame, static_cast<std::int64_t>(probe.laps_per)));
    const auto seconds = frame / fps;
    auto cycles = std::clamp((seconds - start) / (end - start), 0., 1.) * probe.laps;
    bool clip_span = true;
    if (timing == static_cast<std::int64_t>(AudioProbeTiming::tempo)) {
      const auto phase = a.beats(seconds, unit);
      if (std::isfinite(phase)) { cycles = phase * probe.laps; clip_span = false; }
      else {
        if (!result.diagnostic.empty()) result.diagnostic += "; ";
        result.diagnostic += "Audio FX beat data unavailable; using Clip Span timing";
      }
    }
    auto t = cycles - std::floor(cycles);
    // Preserve the final endpoint on an open curve, including default Laps=1.
    // Interior lap boundaries restart at Start (End when reversed).
    if (clip_span && seconds >= end && t == 0.) t = 1.;
    if (direction == 1) t = 1. - t;
    auto u = std::lerp(probe.start, probe.end, t) + probe.offset;
    result.closed = a.curve.contours[0].closed && b.curve.contours[0].closed;
    u = result.closed ? u - std::floor(u) : std::clamp(u, 0., 1.);
    result.normalized_length = u;
    const auto pa = geometry::path_coordinate_at(a.curve, 0, u).point;
    const auto pb = geometry::path_coordinate_at(b.curve, 0, u).point;
    const auto blend = frame - std::floor(frame);
    result.position = {std::lerp(pa.x, pb.x, blend), std::lerp(pa.y, pb.y, blend)};
    result.active = true;
    return result;
  }
  static bool next(int mode, unsigned combination) {
    return mode == int(AudioProbeInterpolation::smooth) ? (combination & 1U) :
        mode == int(AudioProbeInterpolation::linear) ? (combination & 2U) : false;
  }
  // At most four endpoint combinations (Smooth/Linear; Stepped stays at a).
  // Compile once per adjacent frame pair/mode change, on the worker/export path.
  Mix& mix(const std::string& key, const FieldStackSampler& a,
           const FieldStackSampler& b, const std::vector<int>& modes) {
    auto& result = mixes[key];
    if (result.modes == modes && !result.programs[0].empty()) return result;
    result = {};
    result.modes = modes;
    for (const auto mode : result.modes) {
      if (mode == int(AudioProbeInterpolation::smooth)) result.mask |= 1U;
      if (mode == int(AudioProbeInterpolation::linear)) result.mask |= 2U;
    }
    const auto& ap = *a.source_access.programs; const auto& bp = *b.source_access.programs;
    for (unsigned combination = 0; combination < 4; ++combination) {
      if (combination & ~result.mask) continue;
      auto& programs = result.programs[combination];
      for (std::size_t age = 0; age < std::max(ap.size(), bp.size()); ++age) {
        auto layers = ap[std::min(age, ap.size() - 1)].layers();
        const auto& other = bp[std::min(age, bp.size() - 1)].layers();
        for (std::size_t i = 0; i < layers.size(); ++i) if (next(result.modes[i], combination)) layers[i] = other[i];
        programs.emplace_back(std::move(layers));
      }
      result.plans[combination] = FieldLayerProgram::prepare_history(programs);
    }
    return result;
  }
};
AudioProbeSampler::AudioProbeSampler(const Document& d, Uuid owner, Uuid tag, double start, double end, double fps,
                                     std::shared_ptr<AudioProbeFrames> frames)
    : impl_(std::make_unique<Impl>(Impl{d, std::move(owner), std::move(tag), start, end, fps, std::move(frames),
                                        {}, {}, {}, {}})) {}
AudioProbeSampler::~AudioProbeSampler() = default;
const AudioProbeCurve* AudioProbeSampler::curve(const Uuid& probe, double frame) {
  const auto prepared = impl_->prepare(frame);
  const auto probes = audio_probes(impl_->document, impl_->owner);
  const auto at = std::ranges::find(probes, probe, &AudioCurveProbe::id);
  const auto index = std::size_t(at - probes.begin());
  return index < prepared->curves.size() ? &prepared->curves[index] : nullptr;
}
AudioProbeStatus AudioProbeSampler::status(const Uuid& probe, double frame) {
  frame = canonical_frame(frame);
  const auto a = impl_->prepare(std::floor(frame)), b = impl_->prepare(std::floor(frame) + 1.);
  const auto probes = audio_probes(impl_->document, impl_->owner);
  const auto at = std::ranges::find(probes, probe, &AudioCurveProbe::id);
  return impl_->position(frame, std::size_t(at - probes.begin()), *a, *b);
}
std::string AudioProbeSampler::diagnostic(double frame) {
  frame = canonical_frame(frame);
  const auto a = impl_->prepare(std::floor(frame)), b = impl_->prepare(std::floor(frame) + 1.);
  if (a->curves.empty()) return "Audio FX clip has no Curve Probes; using base/keyed parameter values";
  std::string result = a->diagnostic;
  const auto append = [&](const std::string& message) {
    if (message.empty() || result.find(message) != std::string::npos) return;
    if (!result.empty()) result += "; ";
    result += message;
  };
  append(b->diagnostic);
  for (std::size_t i = 0; i < a->curves.size(); ++i) append(impl_->position(frame, i, *a, *b).diagnostic);
  for (const auto& [key, sampler] : a->effects) {
    (void)key;
    for (const auto& layer : sampler.source_access.programs->front().layers())
      if (layer.enabled && std::size_t(layer.probe_position) >= a->curves.size())
        append("Audio FX Field probe position " + std::to_string(layer.probe_position) + " is missing; using first Curve Probe");
  }
  return result;
}
double AudioProbeSampler::value(const Uuid& effect, std::string_view parameter, double base, AudioFilterMode mode, double frame) {
  frame = canonical_frame(frame);
  const auto a = impl_->prepare(std::floor(frame)), b = impl_->prepare(std::floor(frame) + 1.);
  const bool eq_gain = parameter == "output_gain" || parameter.ends_with(".gain");
  const bool gain = parameter == "gain" || eq_gain;
  const auto fallback = gain ? amplitude(base) : base;
  const auto probes = audio_probes(impl_->document, impl_->owner);
  if (probes.empty()) return fallback;
  const auto key = effect.text() + "." + std::string(parameter);
  const auto af = a->effects.find(key), bf = b->effects.find(key);
  if (af == a->effects.end() || bf == b->effects.end()) return fallback;
  const auto& layers = af->second.source_access.programs->front().layers();
  auto& points = impl_->sample_points;
  auto& modes = impl_->sample_modes;
  points.clear();
  modes.clear();
  points.reserve(layers.size());
  modes.reserve(layers.size());
  for (const auto& layer : layers) {
    const auto index = std::size_t(layer.probe_position) < probes.size() ? std::size_t(layer.probe_position) : 0;
    const auto status = impl_->position(frame, index, *a, *b);
    if (layer.enabled && layer.kind == FieldLayerKind::source && !status.active) return fallback;
    points.push_back(status.position);
    modes.push_back(int(sample(impl_->tracks(index).interpolation, frame,
        static_cast<std::int64_t>(probes[index].interpolation))));
  }
  if (impl_->mix_a != a || impl_->mix_b != b) {
    impl_->mixes.clear(); impl_->mix_a = a; impl_->mix_b = b;
  }
  const auto& mix = impl_->mix(key, af->second, bf->second, modes);
  const auto evaluate = [&](unsigned combination) {
    const auto source = [&](std::size_t age, std::size_t layer) {
      const auto& access = (Impl::next(mix.modes[layer], combination) ? bf->second : af->second).source_access;
      return access.sample(std::min(age, access.programs->size() - 1), layer, points[layer]);
    };
    const auto& programs = mix.programs[combination];
    const auto value = programs.size() == 1 ? programs.front().evaluate(base, [&](std::size_t layer) { return source(0, layer); }, parameter) :
        FieldLayerProgram::evaluate_history(programs, mix.plans[combination], base, source, parameter);
    const auto mask = std::clamp(value.mask_weight(), 0., 1.);
    if (gain) return std::lerp(1., amplitude(eq_gain ? std::clamp(value.value, -24., 24.) : value.value), mask);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::wah)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::compressor)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::gate)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::delay)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::reverb)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::distortion)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::chorus)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::tremolo)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::phaser)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::vibrato)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    for (const auto& spec : audio_fx_numbers(AudioEffectKind::eq)) if (spec.member == parameter)
      return std::clamp(std::lerp(spec.default_value, value.value, mask), spec.minimum, spec.maximum);
    if (parameter == "balance") return std::clamp(std::lerp(0., value.value, mask), -100., 100.);
    if (parameter == "width") return std::clamp(std::lerp(100., value.value, mask), 0., 200.);
    const double neutral = parameter == "resonance" ? .707 : mode == AudioFilterMode::low_pass ? 20000. : 20.;
    return std::clamp(std::lerp(neutral, value.value, mask), parameter == "resonance" ? .5 : 20., parameter == "resonance" ? 10. : 20000.);
  };
  const auto t = frame - std::floor(frame), smooth = t * t * (3. - 2. * t);
  const auto first = mix.mask & 1U ? std::lerp(evaluate(0), evaluate(1), smooth) : evaluate(0);
  if (!(mix.mask & 2U)) return first;
  const auto second = mix.mask & 1U ? std::lerp(evaluate(2), evaluate(3), smooth) : evaluate(2);
  return std::lerp(first, second, t);
}
AudioProbeStatus audio_probe_status(const Document& d, const AudioProbeSelection& selection, double frame) {
  const auto* image = d.raster.find_image(selection.owner);
  const auto* board = d.owning_artboard(selection.owner);
  if (!image || !image->video || !board || !std::isfinite(frame)) return {false, false, {}, 0, 0, 0, "Audio FX clip is unavailable"};
  AudioProbeSampler sampler(d, selection.owner, {}, image->video->start_seconds, VideoTimeTable::compile(d, *image)->end(), board->timeline.fps);
  return sampler.status(selection.probe, frame);
}
std::string audio_probe_diagnostic(const Document& d, const AudioFxSelection& selection, double frame) {
  const auto* tag = audio_fx_tag(d, selection);
  const auto* image = d.raster.find_image(selection.owner);
  const auto* board = d.owning_artboard(selection.owner);
  if (!tag || !image || !image->video || !board || !std::isfinite(frame)) return "Audio FX clip is unavailable";
  AudioProbeSampler sampler(d, selection.owner, tag->id, image->video->start_seconds, VideoTimeTable::compile(d, *image)->end(), board->timeline.fps);
  return sampler.diagnostic(frame);
}
}
