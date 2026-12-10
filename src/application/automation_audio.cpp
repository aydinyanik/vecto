#include "vecto/core/automation_audio.hpp"
#include "automation_audio_index.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <unordered_set>

// API-030 (docs/slices/API-030-audio-fx.md): the effect-kind catalog from the shared property registry, the ID index
// and a side-effect free describe of explicit clips' (or artboards') FX Chains, effect stacks and Curve Probes. Edits
// are in automation_audio_edits.cpp.
namespace vecto::core {
namespace {
constexpr std::string_view kEffectPattern = "audio_fx.*.", kProbePattern = "audio_probe.*.";
constexpr std::array<std::string_view, 14> kKindTokens{"gain", "filter", "stereo", "eq", "wah", "compressor", "delay",
    "reverb", "distortion", "chorus", "tremolo", "phaser", "vibrato", "gate"};
static_assert(kKindTokens.size() == kAudioEffectKindLabels.size());

std::span<const std::string_view> choices(std::string_view member) {
  if (member == "mode") return kAudioFilterModeLabels;
  if (member.starts_with("band") && member.ends_with(".type")) return kAudioEqTypeLabels;
  if (member == "wah.mode") return kAudioWahModeLabels;
  if (member == "compressor.detection") return kAudioCompressorDetectionLabels;
  if (member.ends_with(".division")) return kAudioDelayDivisionLabels;
  if (member == "distortion.type") return kAudioDistortionTypeLabels;
  if (member == "chorus.mode") return kAudioChorusModeLabels;
  if (member == "tremolo.mode") return kAudioTremoloModeLabels;
  if (member == "tremolo.shape") return kAudioTremoloShapeLabels;
  if (member == "vibrato.shape") return kAudioVibratoShapeLabels;
  if (member == "phaser.stages") return kAudioPhaserStageLabels;
  if (member == "direction") return kAudioProbeDirectionLabels;
  if (member == "timing") return kAudioProbeTimingLabels;
  if (member == "laps_per") return kAudioProbeLapsPerLabels;
  if (member == "interpolation") return kAudioProbeInterpolationLabels;
  return {};
}
// Address patterns with exactly one '*' before the member (the registry's audio descriptors).
std::string pattern_address(std::string_view pattern, const Uuid& id, std::string_view member) {
  return std::string(pattern.substr(0, pattern.find('*'))) + id.text() + "." + std::string(member);
}
// The registry members `owner` carries under `pattern` for component `id`, "enabled" first, then scrub-table order.
std::vector<AudioMemberSpec> members_of(const Document& document, const Uuid& owner, std::string_view pattern,
                                        const Uuid& id, std::span<const AudioFxNumberSpec> numbers) {
  std::vector<std::pair<std::size_t, AudioMemberSpec>> ranked;
  std::size_t index{};
  for (const auto* descriptor : authored_property_descriptors()) {
    ++index;
    if (!descriptor->id.starts_with(pattern)) continue;
    const auto member = descriptor->id.substr(pattern.size());
    if (member.find('*') != std::string_view::npos) continue;
    const auto binding = bind_authored_property(pattern_address(pattern, id, member));
    if (!binding.property || !bound_value(binding, document, owner)) continue;
    AudioMemberSpec spec{std::string(member), std::string(member), {}, descriptor->type, descriptor->minimum,
                         descriptor->maximum, std::nullopt, descriptor->step, choices(member)};
    auto rank = 1000 + index;
    if (member == "enabled") rank = 0;
    for (std::size_t n = 0; n < numbers.size(); ++n)
      if (numbers[n].member == member) {
        rank = 1 + n;
        spec.label = numbers[n].label;
        spec.units = numbers[n].units;
        spec.default_value = numbers[n].default_value;
      }
    if (member == "enabled") { spec.label = "Enabled"; spec.default_value = 1; }
    ranked.emplace_back(rank, std::move(spec));
  }
  std::ranges::stable_sort(ranked, {}, &std::pair<std::size_t, AudioMemberSpec>::first);
  std::vector<AudioMemberSpec> result;
  for (auto& [rank, spec] : ranked) result.push_back(std::move(spec));
  return result;
}
struct Scratch final {
  Document document;
  Uuid clip, definition;
};
// One audio clip with an empty FX Chain, so the catalog reads the registry exactly as described effects do.
Scratch scratch() {
  Scratch result;
  ImageIntent image;
  image.asset = make_uuid_v7(); image.locator = "catalog.wav"; image.digest = std::string(64, '0');
  image.video.emplace();
  image.video->duration_seconds = 1; image.video->frames_per_second = 24; image.video->source_out = 1;
  image.video->editorial.emplace();
  image.video->editorial->audio = true;
  result.clip = result.document.raster.create_image({result.document.artboard().id, {}, 0}, image);
  const auto tag = result.document.appearance.add_audio_chain(result.clip);
  if (const auto* found = result.document.appearance.find_style_tag(tag)) result.definition = found->definition;
  return result;
}
std::vector<AudioValueView> values_of(const Document& document, const Uuid& owner, std::string_view pattern,
                                      const Uuid& id, std::span<const AudioFxNumberSpec> numbers) {
  std::vector<AudioValueView> result;
  for (const auto& spec : members_of(document, owner, pattern, id, numbers)) {
    const auto address = pattern_address(pattern, id, spec.member);
    const auto binding = bind_authored_property(address);
    result.push_back({spec.member, *bound_value(binding, document, owner),
                      document.find_base_animation_track(owner, address) != nullptr});
  }
  return result;
}
}  // namespace

const std::vector<AudioKindSpec>& automation_audio_kinds() {
  static const auto kinds = [] {
    auto made = scratch();
    std::vector<AudioKindSpec> result;
    for (std::size_t i = 0; i < kKindTokens.size(); ++i) {
      const auto kind = static_cast<AudioEffectKind>(i);
      const AudioEffect effect{make_uuid_v7(), kind};
      (void)made.document.appearance.set_audio_chain(made.definition, AudioFxChain{{effect}});
      result.push_back({std::string(kKindTokens[i]), std::string(kAudioEffectKindLabels[i]),
                        members_of(made.document, made.definition, kEffectPattern, effect.id, audio_fx_numbers(kind))});
    }
    return result;
  }();
  return kinds;
}

const std::vector<AudioMemberSpec>& automation_audio_probe_members() {
  static const auto members = [] {
    auto made = scratch();
    const AudioCurveProbe probe;
    (void)made.document.raster.set_audio_probes(made.clip, {probe});
    return members_of(made.document, made.clip, kProbePattern, probe.id, audio_probe_numbers());
  }();
  return members;
}

bool audio_clip_editable(const Document& document, const Uuid& clip) {
  const auto* image = document.raster.find_image(clip);
  return image && has_audio_stream(*image) && !document.effective_lock(clip, LockScope::full_branch) &&
      !document.effective_lock(clip, LockScope::hierarchy);
}

AudioIndex::AudioIndex(const Document& document) {
  for (const auto& id : document.visible_order()) {
    nodes_.emplace(id.text(), id);
    const auto* image = document.raster.find_image(id);
    if (!image || !has_audio_stream(*image)) continue;
    refs_.emplace(id.text(), AudioRef{AudioComponent::clip, id, {}, {}, {}, {}});
    const bool editable = audio_clip_editable(document, id);
    for (const auto& tag : audio_fx_chains(document, id)) {
      const auto* definition = audio_fx_definition(document, tag);
      refs_.emplace(tag.text(), AudioRef{AudioComponent::chain, id, tag, {}, {}, definition->id});
      for (const auto& effect : definition->audio_fx->effects) {
        const AudioRef ref{AudioComponent::effect, id, tag, effect.id, {}, definition->id};
        // A linked definition resolves through its first editable clip.
        if (const auto [at, added] = refs_.emplace(effect.id.text(), ref); !added && editable &&
            !audio_clip_editable(document, at->second.owner))
          at->second = ref;
        for (const auto& layer : effect.fields) {
          const AudioRef item{AudioComponent::layer, id, tag, effect.id, layer.id, definition->id};
          if (const auto [at, added] = refs_.emplace(layer.id.text(), item); !added && editable &&
              !audio_clip_editable(document, at->second.owner))
            at->second = item;
        }
      }
    }
    for (const auto& probe : image->audio_probes)
      refs_.emplace(probe.id.text(), AudioRef{AudioComponent::probe, id, {}, {}, probe.id, {}});
  }
}

std::optional<AudioRef> AudioIndex::find(std::string_view id) const {
  const auto found = refs_.find(id);
  return found == refs_.end() ? std::nullopt : std::optional{found->second};
}

AudioDescribeResult AutomationCommands::describe_audio(std::span<const std::string> targets,
                                                       std::span<const std::string> artboards) const {
  AudioDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.size() > kAudioTargets || artboards.size() > kAudioTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe at most 64 clips or artboards"};
    return result;
  }
  const auto& document = session.document;
  const AudioIndex index(document);
  std::vector<Uuid> clips;
  for (const auto& name : targets) {
    const auto found = index.find(name);
    if (!found) { result.refused.push_back({name, {}, index.node(name) ? "not_audio" : "not_found"}); continue; }
    if (found->component != AudioComponent::clip) { result.refused.push_back({name, {}, "not_audio"}); continue; }
    if (std::ranges::find(clips, found->owner) != clips.end()) { result.refused.push_back({name, {}, "duplicate"}); continue; }
    clips.push_back(found->owner);
  }
  std::unordered_set<Uuid> boards;
  if (targets.empty() && artboards.empty()) boards.insert(session.active_artboard_id);
  for (const auto& name : artboards) {
    const auto board = std::ranges::find_if(document.artboards(), [&](const ArtboardIntent& b) { return b.id.text() == name; });
    if (board == document.artboards().end()) result.refused.push_back({name, {}, "not_found"});
    else boards.insert(board->id);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "One or more targets were refused"};
    return result;
  }
  if (targets.empty())
    for (const auto& id : document.visible_order()) {
      const auto* image = document.raster.find_image(id);
      const auto* board = image && has_audio_stream(*image) ? document.owning_artboard(id) : nullptr;
      if (board && boards.contains(board->id)) clips.push_back(id);
    }
  for (const auto& clip : clips) {
    if (result.clips.size() == kAudioDescribedClips) { result.truncated = true; break; }
    const auto& image = *document.raster.find_image(clip);
    AudioClipView view{clip.text(), std::string(document.name_of(clip)), is_editorial_audio(image),
                       !audio_clip_editable(document, clip), {}, {}};
    for (const auto& tag : audio_fx_chains(document, clip)) {
      const auto* found = document.appearance.find_style_tag(tag);
      const auto* definition = audio_fx_definition(document, tag);
      AudioChainView chain{tag.text(), definition->id.text(), definition->name, found->enabled,
                           document.find_base_animation_track(clip, audio_chain_address(tag)) != nullptr, {}, {}};
      for (const auto& owner : document.appearance.style_owners(definition->id))
        if (owner != clip) chain.linked.push_back(owner.text());
      for (const auto& effect : definition->audio_fx->effects) {
        const auto kind = static_cast<std::size_t>(effect.kind);
        AudioEffectView item{effect.id.text(), std::string(kKindTokens[kind]), std::string(kAudioEffectKindLabels[kind]),
                             effect.enabled, values_of(document, definition->id, kEffectPattern, effect.id,
                                                       audio_fx_numbers(effect.kind)), effect.fields, {}};
        for (const auto& layer : effect.fields) {
          std::vector<std::string> keyed;
          const auto prefix = audio_field_address(effect.id, layer.id, "");
          for (const auto& track : document.base_animation_tracks())
            if (track.owner == definition->id && track.property.starts_with(prefix))
              keyed.push_back(track.property.substr(prefix.size()));
          item.field_keyed.push_back(std::move(keyed));
        }
        chain.effects.push_back(std::move(item));
      }
      view.chains.push_back(std::move(chain));
    }
    for (const auto& probe : image.audio_probes) {
      AudioProbeView item{probe.id.text(), probe.name, std::nullopt, std::nullopt,
                          values_of(document, clip, kProbePattern, probe.id, audio_probe_numbers())};
      if (probe.curve) item.curve = probe.curve->text();
      if (probe.beat_source) item.beat_source = probe.beat_source->text();
      view.probes.push_back(std::move(item));
    }
    result.clips.push_back(std::move(view));
  }
  return result;
}
}  // namespace vecto::core
