#include "rain_drops_effect_evaluation.hpp"

#include "effector_field_evaluator.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/geometry/rain_drops_simulation.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace vecto::core {
namespace {
using geometry::RainDropParameters;
using geometry::RainDropsDomain;
using geometry::RainDropsFieldSampler;
using geometry::RainDropsFrame;
using geometry::RainDropsSimulation;

constexpr std::uint64_t kFirstCheckpointSteps = 2 * RainDropsSimulation::kStepsPerSecond;
constexpr std::size_t kMaximumCheckpoints = 8;
constexpr std::size_t kMaximumHistories = 6;
// A resized owner restarts its rain, so small size animation keeps one history.
constexpr double kDomainGrid = 32.;
// A drag shows a new value acting over at least this many steps of the last moments.
constexpr std::uint64_t kPreviewSteps = RainDropsSimulation::kStepsPerSecond / 2;

struct HistoryKey final {
  Uuid effect, owner;
  RainDropsDomain domain;
  double fps{}, start{};
  RainDropsSettings settings;
  // Tracks and Fields read the whole document, so any edit restarts those histories.
  std::uint64_t revision{};
  friend bool operator==(const HistoryKey&, const HistoryKey&) = default;
  // The same rain on the same glass, whatever its values.
  [[nodiscard]] bool same_rain(const HistoryKey& other) const noexcept {
    return effect == other.effect && owner == other.owner && domain == other.domain &&
        fps == other.fps && start == other.start && settings.seed == other.settings.seed &&
        settings.max_drops == other.settings.max_drops && settings.pre_roll == other.settings.pre_roll;
  }
};

struct History final {
  explicit History(HistoryKey value) : key(std::move(value)) {}
  const HistoryKey key;
  std::mutex mutex;
  std::optional<RainDropsSimulation> simulation;
  std::vector<RainDropsSimulation> checkpoints;
  std::uint64_t checkpoint_interval{kFirstCheckpointSteps};
  std::uint64_t memo_step{};
  double memo_blend{-1};
  RainDropsSettings memo_look;
  std::shared_ptr<const RainDropsFrame> memo;
};

// Shared by every evaluator, so playback lanes and the editor reuse one replay.
class HistoryRegistry final {
 public:
  static HistoryRegistry& instance() {
    static HistoryRegistry registry;
    return registry;
  }

  [[nodiscard]] std::shared_ptr<History> acquire(const HistoryKey& key) {
    const std::lock_guard lock(mutex_);
    const auto found = std::ranges::find_if(histories_, [&](const auto& history) { return history->key == key; });
    if (found != histories_.end()) {
      // Most recent last; rotating keeps eviction least-recently-used.
      std::rotate(found, found + 1, histories_.end());
      return histories_.back();
    }
    if (histories_.size() >= kMaximumHistories) histories_.erase(histories_.begin());
    histories_.push_back(std::make_shared<History>(key));
    return histories_.back();
  }

  // The exact history when it has already been simulated.
  [[nodiscard]] std::shared_ptr<History> find(const HistoryKey& key) {
    const std::lock_guard lock(mutex_);
    const auto found = std::ranges::find_if(histories_, [&](const auto& history) { return history->key == key; });
    return found == histories_.end() ? nullptr : *found;
  }

  // The most recent history of the same rain, which a drag can continue from.
  [[nodiscard]] std::shared_ptr<History> donor(const HistoryKey& key) {
    const std::lock_guard lock(mutex_);
    for (auto history = histories_.rbegin(); history != histories_.rend(); ++history) {
      if ((*history)->key.same_rain(key)) return *history;
    }
    return nullptr;
  }

 private:
  std::mutex mutex_;
  std::vector<std::shared_ptr<History>> histories_;
};

// What the simulation sees at each moment: animated base values and the Field stack.
class ReplayInputs final {
 public:
  ReplayInputs(const EvalContext& eval, const Document& authored, const EffectEntry& intent, const Uuid& definition,
      const Uuid& owner, AffineTransform owner_inverse, const HistoryKey& key)
      : eval_(eval), authored_(authored), owner_(owner), owner_inverse_(owner_inverse), key_(key) {
    settings_ = intent.rain_drops;
    const auto prefix = effect_animation_property(intent.id, "rain_drops.");
    for (const auto& track : authored.raw_only_animation_tracks()) {
      if (track.owner != definition || !track.enabled || !track.property.starts_with(prefix)) continue;
      const auto id = "rain_drops." + track.property.substr(prefix.size());
      const auto* property = find_rain_drops_property(id);
      if (property) tracks_.push_back({&track, property});
    }
    if (intent.fields.empty()) return;
    layers_ = effect_field_layers(intent);
    targets_ = effect_field_targets(intent);
    for (const auto& target : targets_) {
      if (target.property == "opacity" || rain_drop_is_pixel_target(target.property) ||
          field_layers_for_target(layers_, target.property).empty()) continue;
      const auto member = parameter_member(target.property);
      if (!member) continue;
      driven_.push_back({member, &target});
      field_sampler_.drives_amount = field_sampler_.drives_amount || target.property == "rain_drops.amount";
      field_sampler_.drives_mist = field_sampler_.drives_mist || target.property == "rain_drops.mist";
    }
    if (driven_.empty()) return;
    field_sampler_.sample = [this](float x, float y, std::uint32_t drop, RainDropParameters& row) {
      const std::uint32_t count = std::uint32_t(std::max(key_.settings.max_drops, 1));
      const FieldSampleIndex member{drop % count, count};
      for (const auto& entry : driven_) {
        const double base = double(row.*entry.member);
        const auto value = sampler_.evaluate(base, Point{double(x), double(y)}, drop, {}, member, entry.target->property);
        const double weighted = entry.target->neutral + (value.value - entry.target->neutral) * value.mask_weight();
        row.*entry.member = float(std::clamp(weighted, entry.target->minimum, entry.target->maximum));
      }
    };
  }

  [[nodiscard]] RainDropParameters parameters(std::uint64_t step) {
    if (tracks_.empty()) return geometry::rain_drop_parameters(settings_);
    auto sampled = settings_;
    const double frame = frame_of(step);
    for (const auto& [track, property] : tracks_) {
      const auto value = sample_track(*track, frame);
      if (!value) continue;
      const auto* number = std::get_if<double>(&*value);
      if (number) sampled.*property->member = std::clamp(*number, property->minimum, property->maximum);
    }
    return geometry::rain_drop_parameters(sampled);
  }

  [[nodiscard]] const RainDropsFieldSampler* fields(std::uint64_t step) {
    if (driven_.empty()) return nullptr;
    const double frame = std::floor(frame_of(step));
    if (!prepared_frame_ || *prepared_frame_ != frame) prepare(frame);
    return sampler_ ? &field_sampler_ : nullptr;
  }

 private:
  struct Driven final {
    float RainDropParameters::*member;
    const EffectFieldTarget* target;
  };

  [[nodiscard]] static float RainDropParameters::*parameter_member(std::string_view id) noexcept {
#define VECTO_RAIN_PARAMETER_ROW(MEMBER, ...) \
    if (id == "rain_drops." #MEMBER) return &RainDropParameters::MEMBER;
    VECTO_RAIN_DROPS_PROPERTIES(VECTO_RAIN_PARAMETER_ROW)
#undef VECTO_RAIN_PARAMETER_ROW
    return nullptr;
  }

  [[nodiscard]] double frame_of(std::uint64_t step) const noexcept {
    const double seconds = double(step) / RainDropsSimulation::kStepsPerSecond - key_.settings.pre_roll;
    return key_.start + std::max(seconds, 0.) * key_.fps;
  }

  void prepare(double frame) {
    prepared_frame_ = frame;
    // Fields and their parents move over time, so each moment uses its own pose.
    const auto samples = sample_animation_frame(authored_, frame);
    if (!placed_) placed_ = authored_;
    if (!samples.empty()) {
      std::vector<Uuid> owners;
      owners.reserve(samples.size());
      for (const auto& sample : samples) owners.push_back(sample.owner);
      std::ranges::sort(owners, {}, &Uuid::text);
      owners.erase(std::ranges::unique(owners).begin(), owners.end());
      apply_animation_samples(*placed_, samples, authored_.mutation_revision(), owners);
    }
    auto moment = eval_;
    moment.sampled = &*placed_;
    moment.frame = frame;
    auto to_owner = owner_inverse_;
    if (const auto world = placed_->world_matrix(owner_))
      if (const auto inverted = inverse(*world)) to_owner = *inverted;
    sampler_ = prepare_field_stack_sampler(moment, *placed_, to_owner, layers_);
  }

  const EvalContext& eval_;
  const Document& authored_;
  const Uuid& owner_;
  AffineTransform owner_inverse_;
  const HistoryKey& key_;
  RainDropsSettings settings_;
  std::vector<std::pair<const AnimationTrack*, const RainDropsProperty*>> tracks_;
  std::vector<FieldAssignment> layers_;
  std::vector<EffectFieldTarget> targets_;
  std::vector<Driven> driven_;
  RainDropsFieldSampler field_sampler_;
  FieldStackSampler sampler_;
  std::optional<Document> placed_;
  std::optional<double> prepared_frame_;
};

void store_checkpoint(History& history) {
  const auto& simulation = *history.simulation;
  if (simulation.steps() == 0 || simulation.steps() % history.checkpoint_interval != 0) return;
  if (!history.checkpoints.empty() && history.checkpoints.back().steps() >= simulation.steps()) return;
  history.checkpoints.push_back(simulation);
  if (history.checkpoints.size() <= kMaximumCheckpoints) return;
  // Thin out instead of forgetting: a long timeline keeps evenly spread restart points.
  std::vector<RainDropsSimulation> kept;
  kept.reserve(kMaximumCheckpoints);
  history.checkpoint_interval *= 2;
  for (auto& checkpoint : history.checkpoints) {
    if (checkpoint.steps() % history.checkpoint_interval == 0) kept.push_back(std::move(checkpoint));
  }
  history.checkpoints = std::move(kept);
}

// Starts a drag's preview from the donor's latest state before its last moments.
void warm_start(History& preview, History& donor, std::uint64_t target) {
  const std::lock_guard lock(donor.mutex);
  const std::uint64_t latest = target > kPreviewSteps ? target - kPreviewSteps : 0;
  if (donor.simulation && donor.simulation->steps() <= latest) {
    preview.simulation = donor.simulation;
    return;
  }
  const RainDropsSimulation* start = nullptr;
  for (const auto& checkpoint : donor.checkpoints) {
    if (checkpoint.steps() <= latest) start = &checkpoint;
  }
  if (start) preview.simulation = *start;
}

void advance(History& history, std::uint64_t target, ReplayInputs& inputs) {
  const auto& key = history.key;
  if (history.simulation && history.simulation->steps() > target) history.simulation.reset();
  if (!history.simulation) {
    const RainDropsSimulation* restart = nullptr;
    for (const auto& checkpoint : history.checkpoints) {
      if (checkpoint.steps() <= target) restart = &checkpoint;
    }
    if (restart) {
      history.simulation = *restart;
    } else {
      history.simulation.emplace(key.domain, std::uint32_t(key.settings.seed), key.settings.max_drops);
    }
  }
  auto& simulation = *history.simulation;
  while (simulation.steps() < target) {
    const auto step = simulation.steps();
    const auto base = inputs.parameters(step);
    simulation.step(base, inputs.fields(step));
    store_checkpoint(history);
  }
}
} // namespace

void bind_rain_drops_effects(const EvalContext& eval, const Document& document, std::vector<EvaluatedStyleProgram>& styles,
    Rect bounds, AffineTransform owner_inverse, const Uuid& owner, const TimelineIntent& timeline, EvaluationQuality quality) {
  for (auto& style : styles) {
    for (auto& effect : style.effects) {
      if (effect.type != EffectType::rain_drops) continue;
      effect.rain_drops_water = {};
      if (!effect.enabled || !has_effect_opacity(effect) || bounds.empty() || timeline.fps <= 0) continue;
      const Document& authored = eval.authored ? *eval.authored : document;
      // An FX branch capture evaluates a private copy of the style under a new ID; the
      // tag still names the authored definition, so it replays and shares the same rain.
      const auto* tag = authored.appearance.find_style_tag(style.tag);
      const Uuid definition = tag ? tag->definition : style.definition;
      const auto* entries = authored.effects.effect_entries(definition);
      if (!entries) continue;
      const auto intent = std::ranges::find(*entries, effect.effect, &EffectEntry::id);
      if (intent == entries->end()) continue;

      HistoryKey key;
      key.effect = effect.effect;
      key.owner = owner;
      const double left = std::floor(bounds.x / kDomainGrid) * kDomainGrid;
      const double top = std::floor(bounds.y / kDomainGrid) * kDomainGrid;
      key.domain = {left, top,
                    std::ceil((bounds.x + bounds.width - left) / kDomainGrid) * kDomainGrid,
                    std::ceil((bounds.y + bounds.height - top) / kDomainGrid) * kDomainGrid};
      key.fps = timeline.fps;
      key.start = timeline.playback_start;
      // Seed, Max Drops and Pre-Roll choose a whole history; the sampled value keys it,
      // so a key on Seed cuts to different rain. Everything else samples per step.
      key.settings = intent->rain_drops;
      // Drawing-only values read fresh below, unless a Field stores them per drop.
      if (intent->fields.empty()) {
        for (const auto& property : rain_drops_properties()) {
          if (geometry::rain_drop_is_look(property.id)) key.settings.*property.member = property.default_value;
        }
      }
      key.settings.seed = effect.rain_drops.seed;
      key.settings.max_drops = effect.rain_drops.max_drops;
      key.settings.pre_roll = effect.rain_drops.pre_roll;
      // A track decides its value at every step, so the value under it must not split
      // the history (a sampled document shows a different one on each frame).
      const auto prefix = effect_animation_property(effect.effect, "rain_drops.");
      bool animated = false;
      for (const auto& track : authored.raw_only_animation_tracks()) {
        if (track.owner != definition || !track.property.starts_with(prefix)) continue;
        animated = true;
        const auto id = "rain_drops." + track.property.substr(prefix.size());
        const auto* property = find_rain_drops_property(id);
        if (track.enabled && property && property->field_target) {
          key.settings.*property->member = property->default_value;
        }
      }
      if (animated || !intent->fields.empty()) key.revision = authored.mutation_revision();

      // eval.frame, not frame_of(document): a capture of this rain evaluates a private
      // document copy at the same playhead (a Lens Flare's Dirt Image, an ST Map).
      const double elapsed = (eval.frame - key.start) / timeline.fps + key.settings.pre_roll;
      const double position = std::max(elapsed, 0.) * RainDropsSimulation::kStepsPerSecond;
      const double whole = std::floor(position + 1e-6);
      const auto target = std::uint64_t(whole) + 1;
      const double blend = std::clamp(position - whole, 0., 1.);
      // The sampled effect already has this frame's animated drawing values.
      const auto look = geometry::rain_drop_parameters(effect.rain_drops);

      auto& registry = HistoryRegistry::instance();
      if (quality == EvaluationQuality::interactive && !registry.find(key)) {
        if (const auto donor = registry.donor(key)) {
          // Not registered: a drag must not push the real histories out of the cache.
          History preview(key);
          warm_start(preview, *donor, target);
          ReplayInputs inputs(eval, authored, *intent, definition, owner, owner_inverse, preview.key);
          advance(preview, target, inputs);
          effect.rain_drops_water.frame = std::make_shared<const RainDropsFrame>(preview.simulation->frame(blend, look));
          continue;
        }
      }
      const auto history = registry.acquire(key);
      const std::lock_guard lock(history->mutex);
      if (history->memo && history->memo_step == target && history->memo_blend == blend &&
          history->memo_look == effect.rain_drops) {
        effect.rain_drops_water.frame = history->memo;
        continue;
      }
      ReplayInputs inputs(eval, authored, *intent, definition, owner, owner_inverse, history->key);
      advance(*history, target, inputs);
      history->memo = std::make_shared<const RainDropsFrame>(history->simulation->frame(blend, look));
      history->memo_step = target;
      history->memo_blend = blend;
      history->memo_look = effect.rain_drops;
      effect.rain_drops_water.frame = history->memo;
    }
  }
}
} // namespace vecto::core
