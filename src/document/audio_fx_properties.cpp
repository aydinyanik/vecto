#include "audio_fx_properties.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/audio_fx.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/field_layers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace vecto::core {
bool valid_audio_fx(const AudioFxChain& chain) noexcept {
  if (chain.effects.size() > kAudioEffectLimit) return false;
  for (std::size_t i = 0; i < chain.effects.size(); ++i) {
    const auto& effect = chain.effects[i];
    if (!is_uuid_v7(effect.id.text()) || effect.kind > AudioEffectKind::gate ||
        !std::isfinite(effect.gain_db) || effect.gain_db < kAudioGainFloor || effect.gain_db > 24 ||
        effect.filter_mode > AudioFilterMode::high_pass || !std::isfinite(effect.cutoff_hz) ||
        effect.cutoff_hz < 20 || effect.cutoff_hz > 20000 || !std::isfinite(effect.resonance_q) ||
        effect.resonance_q < .5 || effect.resonance_q > 10 ||
        !std::isfinite(effect.balance_percent) || effect.balance_percent < -100 || effect.balance_percent > 100 ||
        !std::isfinite(effect.width_percent) || effect.width_percent < 0 || effect.width_percent > 200 ||
        !std::isfinite(effect.output_gain_db) || effect.output_gain_db < -24 || effect.output_gain_db > 24 ||
        !valid_field_layers(effect.fields)) return false;
    const auto& w = effect.wah;
    if (w.mode > AudioWahMode::envelope) return false;
    const std::array values{w.position, w.low_frequency, w.high_frequency, w.resonance, w.rate,
        w.depth, w.stereo_phase, w.sensitivity, w.attack, w.release, w.mix};
    const auto specs = audio_fx_numbers(AudioEffectKind::wah);
    for (std::size_t n = 0; n < values.size(); ++n)
      if (!std::isfinite(values[n]) || values[n] < specs[n].minimum || values[n] > specs[n].maximum) return false;
    if (effect.compressor.detection > AudioCompressorDetection::rms) return false;
    const auto gate_specs = audio_fx_numbers(AudioEffectKind::gate);
    for (std::size_t n = 0; n < kAudioGateMembers.size(); ++n) {
      const auto value = effect.gate.*kAudioGateMembers[n];
      if (!std::isfinite(value) || value < gate_specs[n].minimum || value > gate_specs[n].maximum) return false;
    }
    if (effect.delay.division > AudioDelayDivision::sixteenth_triplet) return false;
    if (effect.distortion.type > AudioDistortionType::rate_reduction) return false;
    if (effect.vibrato.shape > AudioTremoloShape::triangle || effect.vibrato.division > AudioDelayDivision::sixteenth_triplet) return false;
    const auto vibrato_specs = audio_fx_numbers(AudioEffectKind::vibrato);
    for (std::size_t n = 0; n < kAudioVibratoMembers.size(); ++n) {
      const auto value = effect.vibrato.*kAudioVibratoMembers[n];
      if (!std::isfinite(value) || value < vibrato_specs[n].minimum || value > vibrato_specs[n].maximum) return false;
    }
    if (effect.phaser.stages > AudioPhaserStages::twelve || effect.phaser.division > AudioDelayDivision::sixteenth_triplet) return false;
    const auto phaser_specs = audio_fx_numbers(AudioEffectKind::phaser);
    for (std::size_t n = 0; n < kAudioPhaserMembers.size(); ++n) {
      const auto value = effect.phaser.*kAudioPhaserMembers[n];
      if (!std::isfinite(value) || value < phaser_specs[n].minimum || value > phaser_specs[n].maximum) return false;
    }
    if (effect.tremolo.mode > AudioTremoloMode::auto_pan || effect.tremolo.shape > AudioTremoloShape::saw_down ||
        effect.tremolo.division > AudioDelayDivision::sixteenth_triplet) return false;
    const auto tremolo_specs = audio_fx_numbers(AudioEffectKind::tremolo);
    for (std::size_t n = 0; n < kAudioTremoloMembers.size(); ++n) {
      const auto value = effect.tremolo.*kAudioTremoloMembers[n];
      if (!std::isfinite(value) || value < tremolo_specs[n].minimum || value > tremolo_specs[n].maximum) return false;
    }
    if (effect.chorus.mode > AudioChorusMode::flanger || effect.chorus.voices < 1 || effect.chorus.voices > 4) return false;
    const auto chorus_specs = audio_fx_numbers(AudioEffectKind::chorus);
    for (std::size_t n = 0; n < kAudioChorusMembers.size(); ++n) {
      const auto value = effect.chorus.*kAudioChorusMembers[n];
      if (!std::isfinite(value) || value < chorus_specs[n].minimum || value > chorus_specs[n].maximum) return false;
    }
    const auto distortion_specs = audio_fx_numbers(AudioEffectKind::distortion);
    for (std::size_t n = 0; n < kAudioDistortionMembers.size(); ++n) {
      const auto value = effect.distortion.*kAudioDistortionMembers[n];
      if (!std::isfinite(value) || value < distortion_specs[n].minimum || value > distortion_specs[n].maximum) return false;
    }
    const auto reverb_specs = audio_fx_numbers(AudioEffectKind::reverb);
    for (std::size_t n = 0; n < kAudioReverbMembers.size(); ++n) {
      const auto value = effect.reverb.*kAudioReverbMembers[n];
      if (!std::isfinite(value) || value < reverb_specs[n].minimum || value > reverb_specs[n].maximum) return false;
    }
    const auto delay_specs = audio_fx_numbers(AudioEffectKind::delay);
    for (std::size_t n = 0; n < kAudioDelayMembers.size(); ++n) {
      const auto value = effect.delay.*kAudioDelayMembers[n];
      if (!std::isfinite(value) || value < delay_specs[n].minimum || value > delay_specs[n].maximum) return false;
    }
    const auto compressor_specs = audio_fx_numbers(AudioEffectKind::compressor);
    for (std::size_t n = 0; n < kAudioCompressorMembers.size(); ++n) {
      const auto value = effect.compressor.*kAudioCompressorMembers[n];
      if (!std::isfinite(value) || value < compressor_specs[n].minimum || value > compressor_specs[n].maximum) return false;
    }
    for (const auto& band : effect.eq_bands)
      if (band.type > AudioEqType::notch || !std::isfinite(band.frequency_hz) || band.frequency_hz < 20 || band.frequency_hz > 20000 ||
          !std::isfinite(band.gain_db) || band.gain_db < -24 || band.gain_db > 24 ||
          !std::isfinite(band.q) || band.q < .1 || band.q > 18) return false;
    for (std::size_t j = 0; j < i; ++j) if (chain.effects[j].id == effect.id) return false;
  }
  return true;
}
bool valid_document_audio_fx(const Document& document, std::unordered_set<Uuid>& identities) {
  for (const auto& appearance : document.appearance.appearances())
    if (audio_fx_chains(document, appearance.owner).size() > kAudioChainLimit) return false;
  for (const auto& definition : document.appearance.style_definitions()) {
    if (!definition.audio_fx) continue;
    if (!definition.entries.empty() || !definition.effects.empty() || !valid_audio_fx(*definition.audio_fx)) return false;
    for (const auto& effect : definition.audio_fx->effects) {
      if (!identities.insert(effect.id).second) return false;
      for (const auto& layer : effect.fields) {
        if (!identities.insert(layer.id).second) return false;
        for (const auto& point : layer.remap) if (!identities.insert(point.id).second) return false;
      }
    }
  }
  for (const auto& tag : document.appearance.style_tags()) {
    if (!audio_fx_definition(document, tag.id)) continue;
    const auto* image = document.raster.find_image(tag.owner);
    if (!image || !image->video || !image->video->editorial) return false;
  }
  for (const auto& image : document.raster.images()) {
    if (image.audio_probes.size() > kAudioProbeLimit || (!image.audio_probes.empty() && !image.video)) return false;
    for (const auto& probe : image.audio_probes)
      if (!valid_audio_probe(probe) || !identities.insert(probe.id).second) return false;
  }
  return true;
}
std::string audio_effect_address(const Uuid& id, std::string_view member) {
  return "audio_fx." + id.text() + "." + std::string(member);
}
std::string audio_chain_address(const Uuid& tag) { return "audio_chain." + tag.text() + ".enabled"; }
std::string audio_probe_address(const Uuid& probe, std::string_view member) {
  return "audio_probe." + probe.text() + "." + std::string(member);
}
std::string audio_field_address(const Uuid& effect, const Uuid& layer, std::string_view member) {
  return "effect." + effect.text() + ".field.layer." + layer.text() + "." + std::string(member);
}
bool valid_audio_probe(const AudioCurveProbe& p) noexcept {
  return is_uuid_v7(p.id.text()) && !p.name.empty() && p.name.size() <= 1024 &&
      (!p.curve || is_uuid_v7(p.curve->text())) && std::isfinite(p.start) && p.start >= 0 && p.start <= 1 &&
      std::isfinite(p.end) && p.end >= 0 && p.end <= 1 && std::isfinite(p.offset) && std::abs(p.offset) <= 1e6 &&
      p.direction <= AudioProbeDirection::reverse && std::isfinite(p.laps) && p.laps > 0 && p.laps <= kAudioProbeMaxLaps &&
      p.timing <= AudioProbeTiming::tempo && p.laps_per <= AudioProbeLapsPer::bar &&
      p.interpolation <= AudioProbeInterpolation::stepped && (!p.beat_source || is_uuid_v7(p.beat_source->text()));
}
bool audio_probe_curve(const Document& d, const Uuid& id) noexcept {
  if (const auto* path = d.find_path(id)) return path->contours.size() == 1;
  if (const auto* primitive = d.find_primitive(id))
    return primitive->kind == PrimitiveKind::line || primitive->kind == PrimitiveKind::circle;
  return false;
}
bool audio_probe_beat_source(const Document& d, const Uuid& id) noexcept {
  if (d.find_sound(id)) return true;
  const auto* image = d.raster.find_image(id);
  return image && image->video && image->video->editorial && image->video->editorial->audio;
}
std::optional<Uuid> audio_effect_definition(const Document& d, const Uuid& id) noexcept {
  for (const auto& definition : d.appearance.style_definitions())
    if (definition.audio_fx && std::ranges::find(definition.audio_fx->effects, id, &AudioEffect::id) != definition.audio_fx->effects.end())
      return definition.id;
  return {};
}
std::span<const AudioCurveProbe> audio_probes(const Document& d, const Uuid& owner) noexcept {
  const auto* image = d.raster.find_image(owner);
  return image ? std::span<const AudioCurveProbe>{image->audio_probes} : std::span<const AudioCurveProbe>{};
}
const AudioCurveProbe* audio_probe(const Document& d, const AudioProbeSelection& ref) noexcept {
  const auto probes = audio_probes(d, ref.owner);
  const auto found = std::ranges::find(probes, ref.probe, &AudioCurveProbe::id);
  return found == probes.end() ? nullptr : &*found;
}
bool RasterFamily::set_audio_probes(const Uuid& owner, std::vector<AudioCurveProbe> probes) {
  const auto* image = find_image(owner);
  if (!image || !image->video || probes.size() > kAudioProbeLimit) return false;
  std::unordered_set<Uuid> ids;
  for (const auto& p : probes) {
    if (!valid_audio_probe(p) || !ids.insert(p.id).second) return false;
    const auto* old = audio_probe(doc(), {owner, p.id});
    if (p.curve && (!old || old->curve != p.curve) && !audio_probe_curve(doc(), *p.curve)) return false;
    if (p.beat_source && (!old || old->beat_source != p.beat_source) && !audio_probe_beat_source(doc(), *p.beat_source)) return false;
  }
  if (image->audio_probes == probes) return true;
  doc().mutable_find<ImageIntent>(owner)->audio_probes = std::move(probes);
  doc().mark_changed({owner}, false);
  return true;
}
bool RasterFamily::set_audio_probe(const Uuid& owner, AudioCurveProbe probe) {
  const auto* image = find_image(owner);
  if (!image) return false;
  auto probes = image->audio_probes;
  const auto at = std::ranges::find(probes, probe.id, &AudioCurveProbe::id);
  if (at == probes.end()) return false;
  *at = std::move(probe);
  return set_audio_probes(owner, std::move(probes));
}
const StyleDefinitionIntent* audio_fx_definition(const Document& document, const Uuid& id) noexcept {
  const auto* tag = document.appearance.find_style_tag(id);
  const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
  return definition && definition->audio_fx ? definition : nullptr;
}
std::vector<Uuid> audio_fx_chains(const Document& document, const Uuid& owner) {
  std::vector<Uuid> result;
  if (const auto* appearance = document.appearance.appearance_of(owner))
    for (const auto& id : appearance->style_tags) if (audio_fx_definition(document, id)) result.push_back(id);
  return result;
}
const StyleTagIntent* audio_fx_tag(const Document& document, const AudioFxSelection& ref) noexcept {
  const auto* appearance = document.appearance.appearance_of(ref.owner);
  if (!appearance) return nullptr;
  for (const auto& id : appearance->style_tags) {
    if (!ref.chain.empty() && id != ref.chain) continue;
    const auto* definition = audio_fx_definition(document, id);
    if (definition && (ref.effect.empty() || std::ranges::find(definition->audio_fx->effects,
        ref.effect, &AudioEffect::id) != definition->audio_fx->effects.end()))
      return document.appearance.find_style_tag(id);
  }
  return nullptr;
}
Uuid AppearanceFamily::add_audio_chain(const Uuid& owner) {
  const auto* image = doc().raster.find_image(owner);
  if (!image || !has_audio_stream(*image) || audio_fx_chains(doc(), owner).size() >= kAudioChainLimit) return {};
  const auto id = add_style_tag(owner);
  const auto* tag = find_style_tag(id);
  if (!tag) return {};
  auto* definition = doc().mutable_find<StyleDefinitionIntent>(tag->definition);
  definition->name = "FX Chain";
  definition->entries.clear();
  definition->audio_fx.emplace();
  return id;
}
bool AppearanceFamily::set_audio_chain(const Uuid& id, AudioFxChain chain) {
  const auto* source = find_style_definition(id);
  if (!source || !source->audio_fx || !valid_audio_fx(chain)) return false;
  if (*source->audio_fx == chain) return true;
  doc().mutable_find<StyleDefinitionIntent>(id)->audio_fx = std::move(chain);
  doc().mark_changed(style_owners(id), false);
  return true;
}
bool AppearanceFamily::rename_audio_chain(const Uuid& id, std::string name) {
  const auto* tag = find_style_tag(id);
  if (!tag || !audio_fx_definition(doc(), id) || name.empty() || name.size() > 1024 ||
      doc().effective_lock(tag->owner, LockScope::hierarchy)) return false;
  const auto definition = tag->definition;
  doc().mutable_find<StyleDefinitionIntent>(definition)->name = std::move(name);
  doc().mark_changed(style_owners(definition), false);
  return true;
}
namespace {
const AudioEffect* find_effect(const StyleDefinitionIntent* definition, const Uuid& id) noexcept {
  if (!definition || !definition->audio_fx) return nullptr;
  const auto& effects = definition->audio_fx->effects;
  const auto it = std::ranges::find(effects, id, &AudioEffect::id);
  return it == effects.end() ? nullptr : &*it;
}
template <auto Member>
bool supports(const AudioEffect& effect) noexcept {
  if constexpr (std::is_same_v<decltype(Member), bool AudioEffect::*>) return true;
  else if constexpr (std::is_same_v<decltype(Member), double AudioEffect::*>) {
    if constexpr (Member == &AudioEffect::gain_db) return effect.kind == AudioEffectKind::gain;
    else if constexpr (Member == &AudioEffect::output_gain_db) return effect.kind == AudioEffectKind::eq;
    else if constexpr (Member == &AudioEffect::balance_percent || Member == &AudioEffect::width_percent)
      return effect.kind == AudioEffectKind::stereo;
    else return effect.kind == AudioEffectKind::filter;
  } else return effect.kind == AudioEffectKind::filter;
}
template <auto Member>
constexpr AuthoredProperty effect_property(std::string_view id, AnimationValueType type,
                                          double minimum = 0, double maximum = 1) {
  AuthoredProperty property{id, type, minimum, maximum, type != AnimationValueType::integer, type != AnimationValueType::number};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* effect = find_effect(document.appearance.find_style_definition(owner), binding.ids[0]);
    if (!effect || !supports<Member>(*effect)) return std::nullopt;
    if constexpr (std::is_enum_v<std::remove_cvref_t<decltype(effect->*Member)>>)
      return static_cast<std::int64_t>(effect->*Member);
    else return effect->*Member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    const auto* definition = document.appearance.find_style_definition(owner);
    const auto* effect = find_effect(definition, binding.ids[0]);
    if (!effect || !supports<Member>(*effect)) return false;
    auto copy = *definition->audio_fx;
    auto& target = *std::ranges::find(copy.effects, binding.ids[0], &AudioEffect::id);
    using T = std::remove_cvref_t<decltype(target.*Member)>;
    if constexpr (std::is_enum_v<T>) target.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else target.*Member = std::get<T>(value);
    return document.appearance.set_audio_chain(owner, std::move(copy));
  };
  return property;
}
template<std::size_t Index, auto Member>
constexpr AuthoredProperty band_property(std::string_view id, double minimum = 0, double maximum = 1) {
  using T = std::remove_cvref_t<decltype(AudioEqBand{}.*Member)>;
  constexpr auto type = std::is_enum_v<T> ? AnimationValueType::integer :
      std::is_same_v<T, bool> ? AnimationValueType::boolean : AnimationValueType::number;
  AuthoredProperty p{id, type, minimum, maximum, type != AnimationValueType::integer, type != AnimationValueType::number};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::eq) return {};
    if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>(e->eq_bands[Index].*Member);
    else return e->eq_bands[Index].*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::eq) return false;
    auto copy = *definition->audio_fx;
    auto& band = std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->eq_bands[Index];
    if constexpr (std::is_enum_v<T>) band.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else band.*Member = std::get<T>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
constexpr AuthoredProperty tag_enabled() {
  AuthoredProperty p{"audio_chain.*.enabled", AnimationValueType::boolean, 0, 1, true, true};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = audio_fx_tag(d, {owner, {}, b.ids[0]});
    return tag ? std::optional<AnimationValue>{tag->enabled} : std::nullopt;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* tag = audio_fx_tag(d, {owner, {}, b.ids[0]});
    return tag && (tag->enabled == std::get<bool>(value) || d.appearance.set_style_tag_enabled(tag->id, std::get<bool>(value)));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty wah_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype(AudioWahParameters{}.*Member)>;
  constexpr bool discrete = std::is_enum_v<T>;
  AuthoredProperty p{name, discrete ? AnimationValueType::integer : AnimationValueType::number, low, high, !discrete, discrete};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::wah) return {};
    if constexpr (discrete) return static_cast<std::int64_t>(e->wah.*Member);
    else return e->wah.*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::wah) return false;
    auto copy = *definition->audio_fx;
    auto& w = std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->wah;
    if constexpr (discrete) w.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else w.*Member = std::get<T>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty compressor_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype(AudioCompressorParameters{}.*Member)>;
  constexpr auto type = std::is_enum_v<T> ? AnimationValueType::integer :
      std::is_same_v<T, bool> ? AnimationValueType::boolean : AnimationValueType::number;
  AuthoredProperty p{name, type, low, high, type != AnimationValueType::integer, type != AnimationValueType::number};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::compressor) return {};
    if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>(e->compressor.*Member);
    else return e->compressor.*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::compressor) return false;
    auto copy = *definition->audio_fx;
    auto& c = std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->compressor;
    if constexpr (std::is_enum_v<T>) c.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else c.*Member = std::get<T>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty delay_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype(AudioDelayParameters{}.*Member)>;
  constexpr auto type = std::is_enum_v<T> ? AnimationValueType::integer :
      std::is_same_v<T, bool> ? AnimationValueType::boolean : AnimationValueType::number;
  AuthoredProperty p{name, type, low, high, type != AnimationValueType::integer, type != AnimationValueType::number};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::delay) return {};
    if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>(e->delay.*Member);
    else return e->delay.*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::delay) return false;
    auto copy = *definition->audio_fx;
    auto& delay = std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->delay;
    if constexpr (std::is_enum_v<T>) delay.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else delay.*Member = std::get<T>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty distortion_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype(AudioDistortionParameters{}.*Member)>;
  constexpr auto type = std::is_enum_v<T> ? AnimationValueType::integer : AnimationValueType::number;
  AuthoredProperty p{name, type, low, high, !std::is_enum_v<T>, std::is_enum_v<T>};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::distortion) return {};
    if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>(e->distortion.*Member);
    else return e->distortion.*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::distortion) return false;
    auto copy = *definition->audio_fx;
    auto& p = std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->distortion;
    if constexpr (std::is_enum_v<T>) p.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else p.*Member = std::get<T>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty chorus_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype(AudioChorusParameters{}.*Member)>;
  constexpr bool discrete = !std::is_same_v<T, double>;
  AuthoredProperty p{name, discrete ? AnimationValueType::integer : AnimationValueType::number, low, high, !discrete, discrete};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::chorus) return {};
    if constexpr (discrete) return static_cast<std::int64_t>(e->chorus.*Member);
    else return e->chorus.*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::chorus) return false;
    auto copy = *definition->audio_fx;
    auto& parameters = std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->chorus;
    if constexpr (discrete) parameters.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else parameters.*Member = std::get<double>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty tremolo_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype(AudioTremoloParameters{}.*Member)>;
  constexpr bool discrete = !std::is_same_v<T, double>;
  constexpr auto type = std::is_same_v<T, bool> ? AnimationValueType::boolean :
      discrete ? AnimationValueType::integer : AnimationValueType::number;
  AuthoredProperty p{name, type, low, high, !discrete, discrete};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::tremolo) return {};
    if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>(e->tremolo.*Member);
    else return e->tremolo.*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::tremolo) return false;
    auto copy = *definition->audio_fx;
    auto& parameters = std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->tremolo;
    if constexpr (std::is_enum_v<T>) parameters.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else parameters.*Member = std::get<T>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member, auto Group = &AudioEffect::phaser, AudioEffectKind Kind = AudioEffectKind::phaser>
constexpr AuthoredProperty phaser_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype((AudioEffect{}.*Group).*Member)>;
  constexpr bool discrete = !std::is_same_v<T, double>;
  constexpr auto type = std::is_same_v<T, bool> ? AnimationValueType::boolean :
      discrete ? AnimationValueType::integer : AnimationValueType::number;
  AuthoredProperty p{name, type, low, high, !discrete, discrete};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != Kind) return {};
    if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>((e->*Group).*Member);
    else return (e->*Group).*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != Kind) return false;
    auto copy = *definition->audio_fx;
    auto& parameters = (*std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)).*Group;
    if constexpr (std::is_enum_v<T>) parameters.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else parameters.*Member = std::get<T>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty reverb_property(std::string_view name, double low, double high) {
  AuthoredProperty p{name, AnimationValueType::number, low, high, true, false};
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* e = find_effect(d.appearance.find_style_definition(owner), b.ids[0]);
    if (!e || e->kind != AudioEffectKind::reverb) return {};
    return e->reverb.*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* definition = d.appearance.find_style_definition(owner);
    const auto* e = find_effect(definition, b.ids[0]);
    if (!e || e->kind != AudioEffectKind::reverb) return false;
    auto copy = *definition->audio_fx;
    std::ranges::find(copy.effects, b.ids[0], &AudioEffect::id)->reverb.*Member = std::get<double>(value);
    return d.appearance.set_audio_chain(owner, std::move(copy));
  };
  return p;
}
template<auto Member>
constexpr AuthoredProperty probe_property(std::string_view name, double low, double high) {
  using T = std::remove_cvref_t<decltype(AudioCurveProbe{}.*Member)>;
  constexpr bool discrete = std::is_enum_v<T>;
  AuthoredProperty p{name, discrete ? AnimationValueType::integer : AnimationValueType::number, low, high, !discrete, discrete};
  if constexpr (std::is_same_v<T, double>)
    if constexpr (Member == &AudioCurveProbe::laps) p.clamp = false;
  p.read = [](const PropertyBinding& b, const Document& d, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* probe = audio_probe(d, {owner, b.ids[0]});
    if (!probe) return {};
    if constexpr (discrete) return static_cast<std::int64_t>(probe->*Member);
    else return probe->*Member;
  };
  p.write = [](const PropertyBinding& b, Document& d, const Uuid& owner, const AnimationValue& value) {
    const auto* source = audio_probe(d, {owner, b.ids[0]});
    if (!source) return false;
    auto probe = *source;
    if constexpr (discrete) probe.*Member = static_cast<T>(std::get<std::int64_t>(value));
    else probe.*Member = std::get<T>(value);
    return d.raster.set_audio_probe(owner, std::move(probe));
  };
  return p;
}
constexpr std::array properties{
    phaser_property<&AudioGateParameters::threshold, &AudioEffect::gate, AudioEffectKind::gate>("audio_fx.*.gate.threshold", -80, 0),
    phaser_property<&AudioGateParameters::range, &AudioEffect::gate, AudioEffectKind::gate>("audio_fx.*.gate.range", 0, 80),
    phaser_property<&AudioGateParameters::attack, &AudioEffect::gate, AudioEffectKind::gate>("audio_fx.*.gate.attack", .1, 100),
    phaser_property<&AudioGateParameters::hold, &AudioEffect::gate, AudioEffectKind::gate>("audio_fx.*.gate.hold", 0, 2000),
    phaser_property<&AudioGateParameters::release, &AudioEffect::gate, AudioEffectKind::gate>("audio_fx.*.gate.release", 5, 4000),
    phaser_property<&AudioGateParameters::hysteresis, &AudioEffect::gate, AudioEffectKind::gate>("audio_fx.*.gate.hysteresis", 0, 24),
    phaser_property<&AudioVibratoParameters::rate, &AudioEffect::vibrato, AudioEffectKind::vibrato>("audio_fx.*.vibrato.rate", .1, 15),
    phaser_property<&AudioVibratoParameters::depth, &AudioEffect::vibrato, AudioEffectKind::vibrato>("audio_fx.*.vibrato.depth", 0, 200),
    phaser_property<&AudioVibratoParameters::stereo_phase, &AudioEffect::vibrato, AudioEffectKind::vibrato>("audio_fx.*.vibrato.stereo_phase", 0, 180),
    phaser_property<&AudioVibratoParameters::shape, &AudioEffect::vibrato, AudioEffectKind::vibrato>("audio_fx.*.vibrato.shape", 0, 1),
    phaser_property<&AudioVibratoParameters::sync, &AudioEffect::vibrato, AudioEffectKind::vibrato>("audio_fx.*.vibrato.sync", 0, 1),
    phaser_property<&AudioVibratoParameters::division, &AudioEffect::vibrato, AudioEffectKind::vibrato>("audio_fx.*.vibrato.division", 0, 14),
    tag_enabled(),
    phaser_property<&AudioPhaserParameters::stages>("audio_fx.*.phaser.stages", 0, 4),
    phaser_property<&AudioPhaserParameters::sync>("audio_fx.*.phaser.sync", 0, 1),
    phaser_property<&AudioPhaserParameters::division>("audio_fx.*.phaser.division", 0, 14),
    phaser_property<&AudioPhaserParameters::rate>("audio_fx.*.phaser.rate", .01, 10),
    phaser_property<&AudioPhaserParameters::depth>("audio_fx.*.phaser.depth", 0, 100),
    phaser_property<&AudioPhaserParameters::low_frequency>("audio_fx.*.phaser.low_frequency", 20, 20000),
    phaser_property<&AudioPhaserParameters::high_frequency>("audio_fx.*.phaser.high_frequency", 20, 20000),
    phaser_property<&AudioPhaserParameters::feedback>("audio_fx.*.phaser.feedback", -95, 95),
    phaser_property<&AudioPhaserParameters::stereo_phase>("audio_fx.*.phaser.stereo_phase", 0, 180),
    phaser_property<&AudioPhaserParameters::mix>("audio_fx.*.phaser.mix", 0, 100),
    tremolo_property<&AudioTremoloParameters::mode>("audio_fx.*.tremolo.mode", 0, 1),
    tremolo_property<&AudioTremoloParameters::shape>("audio_fx.*.tremolo.shape", 0, 4),
    tremolo_property<&AudioTremoloParameters::sync>("audio_fx.*.tremolo.sync", 0, 1),
    tremolo_property<&AudioTremoloParameters::division>("audio_fx.*.tremolo.division", 0, 14),
    tremolo_property<&AudioTremoloParameters::rate>("audio_fx.*.tremolo.rate", .01, 20),
    tremolo_property<&AudioTremoloParameters::depth>("audio_fx.*.tremolo.depth", 0, 100),
    tremolo_property<&AudioTremoloParameters::phase>("audio_fx.*.tremolo.phase", 0, 360),
    tremolo_property<&AudioTremoloParameters::stereo_phase>("audio_fx.*.tremolo.stereo_phase", 0, 180),
    distortion_property<&AudioDistortionParameters::type>("audio_fx.*.distortion.type", 0, 4),
    chorus_property<&AudioChorusParameters::mode>("audio_fx.*.chorus.mode", 0, 1),
    chorus_property<&AudioChorusParameters::rate>("audio_fx.*.chorus.rate", .01, 10),
    chorus_property<&AudioChorusParameters::depth>("audio_fx.*.chorus.depth", 0, 100),
    chorus_property<&AudioChorusParameters::delay>("audio_fx.*.chorus.delay", .5, 40),
    chorus_property<&AudioChorusParameters::feedback>("audio_fx.*.chorus.feedback", -95, 95),
    chorus_property<&AudioChorusParameters::spread>("audio_fx.*.chorus.spread", 0, 180),
    chorus_property<&AudioChorusParameters::mix>("audio_fx.*.chorus.mix", 0, 100),
    chorus_property<&AudioChorusParameters::voices>("audio_fx.*.chorus.voices", 1, 4),
    distortion_property<&AudioDistortionParameters::drive>("audio_fx.*.distortion.drive", 0, 48),
    distortion_property<&AudioDistortionParameters::bias>("audio_fx.*.distortion.bias", -100, 100),
    distortion_property<&AudioDistortionParameters::tone>("audio_fx.*.distortion.tone", 500, 20000),
    distortion_property<&AudioDistortionParameters::output>("audio_fx.*.distortion.output", -24, 12),
    distortion_property<&AudioDistortionParameters::mix>("audio_fx.*.distortion.mix", 0, 100),
    distortion_property<&AudioDistortionParameters::bits>("audio_fx.*.distortion.bits", 1, 24),
    distortion_property<&AudioDistortionParameters::rate>("audio_fx.*.distortion.rate", 100, 48000),
    reverb_property<&AudioReverbParameters::size>("audio_fx.*.reverb.size", 0, 100),
    reverb_property<&AudioReverbParameters::decay>("audio_fx.*.reverb.decay", .1, 20),
    reverb_property<&AudioReverbParameters::damping>("audio_fx.*.reverb.damping", 0, 100),
    reverb_property<&AudioReverbParameters::pre_delay>("audio_fx.*.reverb.pre_delay", 0, 250),
    reverb_property<&AudioReverbParameters::width>("audio_fx.*.reverb.width", 0, 100),
    reverb_property<&AudioReverbParameters::mix>("audio_fx.*.reverb.mix", 0, 100),
    delay_property<&AudioDelayParameters::time>("audio_fx.*.delay.time", 1, 2000),
    delay_property<&AudioDelayParameters::feedback>("audio_fx.*.delay.feedback", 0, 95),
    delay_property<&AudioDelayParameters::high_cut>("audio_fx.*.delay.high_cut", 200, 20000),
    delay_property<&AudioDelayParameters::mix>("audio_fx.*.delay.mix", 0, 100),
    delay_property<&AudioDelayParameters::sync>("audio_fx.*.delay.sync", 0, 1),
    delay_property<&AudioDelayParameters::ping_pong>("audio_fx.*.delay.ping_pong", 0, 1),
    delay_property<&AudioDelayParameters::division>("audio_fx.*.delay.division", 0, 14),
    compressor_property<&AudioCompressorParameters::threshold>("audio_fx.*.compressor.threshold", -60, 0),
    compressor_property<&AudioCompressorParameters::ratio>("audio_fx.*.compressor.ratio", 1, 20),
    compressor_property<&AudioCompressorParameters::knee>("audio_fx.*.compressor.knee", 0, 24),
    compressor_property<&AudioCompressorParameters::attack>("audio_fx.*.compressor.attack", .1, 200),
    compressor_property<&AudioCompressorParameters::release>("audio_fx.*.compressor.release", 5, 2000),
    compressor_property<&AudioCompressorParameters::makeup>("audio_fx.*.compressor.makeup", -12, 24),
    compressor_property<&AudioCompressorParameters::mix>("audio_fx.*.compressor.mix", 0, 100),
    compressor_property<&AudioCompressorParameters::stereo_link>("audio_fx.*.compressor.stereo_link", 0, 1),
    compressor_property<&AudioCompressorParameters::detection>("audio_fx.*.compressor.detection", 0, 1),
    wah_property<&AudioWahParameters::mode>("audio_fx.*.wah.mode", 0, 2),
    wah_property<&AudioWahParameters::position>("audio_fx.*.wah.position", 0, 100),
    wah_property<&AudioWahParameters::low_frequency>("audio_fx.*.wah.low_frequency", 20, 20000),
    wah_property<&AudioWahParameters::high_frequency>("audio_fx.*.wah.high_frequency", 20, 20000),
    wah_property<&AudioWahParameters::resonance>("audio_fx.*.wah.resonance", .5, 20),
    wah_property<&AudioWahParameters::rate>("audio_fx.*.wah.rate", .01, 20),
    wah_property<&AudioWahParameters::depth>("audio_fx.*.wah.depth", 0, 100),
    wah_property<&AudioWahParameters::stereo_phase>("audio_fx.*.wah.stereo_phase", 0, 180),
    wah_property<&AudioWahParameters::sensitivity>("audio_fx.*.wah.sensitivity", -40, 20),
    wah_property<&AudioWahParameters::attack>("audio_fx.*.wah.attack", 1, 500),
    wah_property<&AudioWahParameters::release>("audio_fx.*.wah.release", 5, 2000),
    wah_property<&AudioWahParameters::mix>("audio_fx.*.wah.mix", 0, 100),
    probe_property<&AudioCurveProbe::start>("audio_probe.*.start", 0, 1),
    probe_property<&AudioCurveProbe::end>("audio_probe.*.end", 0, 1),
    probe_property<&AudioCurveProbe::offset>("audio_probe.*.offset", -1e6, 1e6),
    probe_property<&AudioCurveProbe::direction>("audio_probe.*.direction", 0, 1),
    probe_property<&AudioCurveProbe::laps>("audio_probe.*.laps", kAudioProbeMinLaps, kAudioProbeMaxLaps),
    probe_property<&AudioCurveProbe::timing>("audio_probe.*.timing", 0, 1),
    probe_property<&AudioCurveProbe::laps_per>("audio_probe.*.laps_per", 0, 1),
    probe_property<&AudioCurveProbe::interpolation>("audio_probe.*.interpolation", 0, 2),
    effect_property<&AudioEffect::enabled>("audio_fx.*.enabled", AnimationValueType::boolean),
    effect_property<&AudioEffect::gain_db>("audio_fx.*.gain", AnimationValueType::number, kAudioGainFloor, 24),
    effect_property<&AudioEffect::filter_mode>("audio_fx.*.mode", AnimationValueType::integer),
    effect_property<&AudioEffect::cutoff_hz>("audio_fx.*.cutoff", AnimationValueType::number, 20, 20000),
    effect_property<&AudioEffect::resonance_q>("audio_fx.*.resonance", AnimationValueType::number, .5, 10),
    effect_property<&AudioEffect::balance_percent>("audio_fx.*.balance", AnimationValueType::number, -100, 100),
    effect_property<&AudioEffect::width_percent>("audio_fx.*.width", AnimationValueType::number, 0, 200),
    effect_property<&AudioEffect::output_gain_db>("audio_fx.*.output_gain", AnimationValueType::number, -24, 24),
    band_property<0, &AudioEqBand::type>("audio_fx.*.band1.type", 0, 6),
    band_property<0, &AudioEqBand::frequency_hz>("audio_fx.*.band1.frequency", 20, 20000),
    band_property<0, &AudioEqBand::gain_db>("audio_fx.*.band1.gain", -24, 24),
    band_property<0, &AudioEqBand::q>("audio_fx.*.band1.q", .1, 18),
    band_property<0, &AudioEqBand::enabled>("audio_fx.*.band1.enabled"),
    band_property<1, &AudioEqBand::type>("audio_fx.*.band2.type", 0, 6),
    band_property<1, &AudioEqBand::frequency_hz>("audio_fx.*.band2.frequency", 20, 20000),
    band_property<1, &AudioEqBand::gain_db>("audio_fx.*.band2.gain", -24, 24),
    band_property<1, &AudioEqBand::q>("audio_fx.*.band2.q", .1, 18),
    band_property<1, &AudioEqBand::enabled>("audio_fx.*.band2.enabled"),
    band_property<2, &AudioEqBand::type>("audio_fx.*.band3.type", 0, 6),
    band_property<2, &AudioEqBand::frequency_hz>("audio_fx.*.band3.frequency", 20, 20000),
    band_property<2, &AudioEqBand::gain_db>("audio_fx.*.band3.gain", -24, 24),
    band_property<2, &AudioEqBand::q>("audio_fx.*.band3.q", .1, 18),
    band_property<2, &AudioEqBand::enabled>("audio_fx.*.band3.enabled"),
    band_property<3, &AudioEqBand::type>("audio_fx.*.band4.type", 0, 6),
    band_property<3, &AudioEqBand::frequency_hz>("audio_fx.*.band4.frequency", 20, 20000),
    band_property<3, &AudioEqBand::gain_db>("audio_fx.*.band4.gain", -24, 24),
    band_property<3, &AudioEqBand::q>("audio_fx.*.band4.q", .1, 18),
    band_property<3, &AudioEqBand::enabled>("audio_fx.*.band4.enabled")};
constexpr std::array gain_numbers{AudioFxNumberSpec{"gain", "Gain", "dB", kAudioGainFloor, 24, 0, .1, false}};
constexpr std::array vibrato_numbers{
    AudioFxNumberSpec{"vibrato.rate", "Rate", "Hz", .1, 15, 5, .1, true},
    AudioFxNumberSpec{"vibrato.depth", "Depth", "cents", 0, 200, 30, 1, false},
    AudioFxNumberSpec{"vibrato.stereo_phase", "Stereo Phase", "deg", 0, 180, 0, 1, false}};
constexpr std::array phaser_numbers{
    AudioFxNumberSpec{"phaser.rate", "Rate", "Hz", .01, 10, .5, .01, true},
    AudioFxNumberSpec{"phaser.depth", "Depth", "%", 0, 100, 100, 1, false},
    AudioFxNumberSpec{"phaser.low_frequency", "Low", "Hz", 20, 20000, 200, 1, true},
    AudioFxNumberSpec{"phaser.high_frequency", "High", "Hz", 20, 20000, 4000, 1, true},
    AudioFxNumberSpec{"phaser.feedback", "Feedback", "%", -95, 95, 50, 1, false},
    AudioFxNumberSpec{"phaser.stereo_phase", "Stereo Phase", "deg", 0, 180, 90, 1, false},
    AudioFxNumberSpec{"phaser.mix", "Mix", "%", 0, 100, 50, 1, false}};
constexpr std::array tremolo_numbers{
    AudioFxNumberSpec{"tremolo.rate", "Rate", "Hz", .01, 20, 4, .01, true},
    AudioFxNumberSpec{"tremolo.depth", "Depth", "%", 0, 100, 50, 1, false},
    AudioFxNumberSpec{"tremolo.phase", "Phase", "deg", 0, 360, 0, 1, false},
    AudioFxNumberSpec{"tremolo.stereo_phase", "Stereo Phase", "deg", 0, 180, 0, 1, false}};
constexpr std::array reverb_numbers{
    AudioFxNumberSpec{"reverb.size", "Size", "%", 0, 100, 50, 1, false},
    AudioFxNumberSpec{"reverb.decay", "Decay", "s", .1, 20, 2, .1, true},
    AudioFxNumberSpec{"reverb.damping", "Damping", "%", 0, 100, 40, 1, false},
    AudioFxNumberSpec{"reverb.pre_delay", "Pre-delay", "ms", 0, 250, 20, 1, false},
    AudioFxNumberSpec{"reverb.width", "Width", "%", 0, 100, 100, 1, false},
    AudioFxNumberSpec{"reverb.mix", "Mix", "%", 0, 100, 25, 1, false}};
constexpr std::array distortion_numbers{
    AudioFxNumberSpec{"distortion.drive", "Drive", "dB", 0, 48, 12, .1, false},
    AudioFxNumberSpec{"distortion.bias", "Bias", "%", -100, 100, 0, 1, false},
    AudioFxNumberSpec{"distortion.tone", "Tone", "Hz", 500, 20000, 12000, 1, true},
    AudioFxNumberSpec{"distortion.output", "Output", "dB", -24, 12, 0, .1, false},
    AudioFxNumberSpec{"distortion.mix", "Mix", "%", 0, 100, 100, 1, false},
    AudioFxNumberSpec{"distortion.bits", "Bits", "bits", 1, 24, 8, .1, false},
    AudioFxNumberSpec{"distortion.rate", "Rate", "Hz", 100, 48000, 8000, 1, true}};
constexpr std::array chorus_numbers{
    AudioFxNumberSpec{"chorus.rate", "Rate", "Hz", .01, 10, .8, .01, true},
    AudioFxNumberSpec{"chorus.depth", "Depth", "%", 0, 100, 50, 1, false},
    AudioFxNumberSpec{"chorus.delay", "Delay", "ms", .5, 40, 15, .1, false},
    AudioFxNumberSpec{"chorus.feedback", "Feedback", "%", -95, 95, 0, 1, false},
    AudioFxNumberSpec{"chorus.spread", "Stereo Spread", "deg", 0, 180, 90, 1, false},
    AudioFxNumberSpec{"chorus.mix", "Mix", "%", 0, 100, 50, 1, false},
    AudioFxNumberSpec{"chorus.voices", "Voices", "", 1, 4, 2, 1, false}};
constexpr auto chorus_mode_numbers = [] {
  auto result = chorus_numbers; result[2].minimum = 5.; return result;
}();
constexpr auto flanger_mode_numbers = [] {
  auto result = chorus_numbers;
  result[0].default_value = .25; result[2].maximum = 10.; result[2].default_value = 2.;
  result[3].default_value = 50.; return result;
}();
constexpr std::array delay_numbers{
    AudioFxNumberSpec{"delay.time", "Time", "ms", 1, 2000, 375, 1, true},
    AudioFxNumberSpec{"delay.feedback", "Feedback", "%", 0, 95, 35, 1, false},
    AudioFxNumberSpec{"delay.high_cut", "High Cut", "Hz", 200, 20000, 8000, 1, true},
    AudioFxNumberSpec{"delay.mix", "Mix", "%", 0, 100, 30, 1, false}};
constexpr std::array compressor_numbers{
    AudioFxNumberSpec{"compressor.threshold", "Threshold", "dB", -60, 0, -18, .1, false},
    AudioFxNumberSpec{"compressor.ratio", "Ratio", ":1", 1, 20, 4, .1, false},
    AudioFxNumberSpec{"compressor.knee", "Knee", "dB", 0, 24, 6, .1, false},
    AudioFxNumberSpec{"compressor.attack", "Attack", "ms", .1, 200, 10, .1, true},
    AudioFxNumberSpec{"compressor.release", "Release", "ms", 5, 2000, 100, 1, true},
    AudioFxNumberSpec{"compressor.makeup", "Makeup", "dB", -12, 24, 0, .1, false},
    AudioFxNumberSpec{"compressor.mix", "Mix", "%", 0, 100, 100, 1, false}};
constexpr std::array gate_numbers{
    AudioFxNumberSpec{"gate.threshold", "Threshold", "dB", -80, 0, -40, .1, false},
    AudioFxNumberSpec{"gate.range", "Range", "dB", 0, 80, 80, .1, false},
    AudioFxNumberSpec{"gate.attack", "Attack", "ms", .1, 100, 1, .1, true},
    AudioFxNumberSpec{"gate.hold", "Hold", "ms", 0, 2000, 50, 1, false},
    AudioFxNumberSpec{"gate.release", "Release", "ms", 5, 4000, 150, 1, true},
    AudioFxNumberSpec{"gate.hysteresis", "Hysteresis", "dB", 0, 24, 4, .1, false}};
constexpr std::array wah_numbers{
    AudioFxNumberSpec{"wah.position", "Position", "%", 0, 100, 50, 1, false},
    AudioFxNumberSpec{"wah.low_frequency", "Low", "Hz", 20, 20000, 350, 1, true},
    AudioFxNumberSpec{"wah.high_frequency", "High", "Hz", 20, 20000, 2200, 1, true},
    AudioFxNumberSpec{"wah.resonance", "Resonance", "Q", .5, 20, 5, .01, false},
    AudioFxNumberSpec{"wah.rate", "Rate", "Hz", .01, 20, 1.5, .01, true},
    AudioFxNumberSpec{"wah.depth", "Depth", "%", 0, 100, 100, 1, false},
    AudioFxNumberSpec{"wah.stereo_phase", "Stereo Phase", "deg", 0, 180, 0, 1, false},
    AudioFxNumberSpec{"wah.sensitivity", "Sensitivity", "dB", -40, 20, 0, .1, false},
    AudioFxNumberSpec{"wah.attack", "Attack", "ms", 1, 500, 10, 1, true},
    AudioFxNumberSpec{"wah.release", "Release", "ms", 5, 2000, 150, 1, true},
    AudioFxNumberSpec{"wah.mix", "Mix", "%", 0, 100, 100, 1, false}};
constexpr std::array probe_numbers{
    AudioFxNumberSpec{"start", "Start", "", 0, 1, 0, .01, false},
    AudioFxNumberSpec{"end", "End", "", 0, 1, 1, .01, false},
    AudioFxNumberSpec{"offset", "Offset", "", -1e6, 1e6, 0, .01, false},
    AudioFxNumberSpec{"laps", "Laps", "", kAudioProbeMinLaps, kAudioProbeMaxLaps, 1, .01, false}};
constexpr std::array filter_numbers{
    AudioFxNumberSpec{"cutoff", "Cutoff", "Hz", 20, 20000, 1000, 1, true},
    AudioFxNumberSpec{"resonance", "Resonance", "Q", .5, 10, .707, .01, false}};
constexpr std::array stereo_numbers{
    AudioFxNumberSpec{"balance", "Balance", "%", -100, 100, 0, 1, false},
    AudioFxNumberSpec{"width", "Width", "%", 0, 200, 100, 1, false}};
constexpr std::array eq_numbers{
    AudioFxNumberSpec{"band1.frequency", "Band 1 Frequency", "Hz", 20, 20000, 100, 1, true},
    AudioFxNumberSpec{"band1.gain", "Band 1 Gain", "dB", -24, 24, 0, .1, false},
    AudioFxNumberSpec{"band1.q", "Band 1 Q", "Q", .1, 18, .707, .01, false},
    AudioFxNumberSpec{"band2.frequency", "Band 2 Frequency", "Hz", 20, 20000, 500, 1, true},
    AudioFxNumberSpec{"band2.gain", "Band 2 Gain", "dB", -24, 24, 0, .1, false},
    AudioFxNumberSpec{"band2.q", "Band 2 Q", "Q", .1, 18, .707, .01, false},
    AudioFxNumberSpec{"band3.frequency", "Band 3 Frequency", "Hz", 20, 20000, 2000, 1, true},
    AudioFxNumberSpec{"band3.gain", "Band 3 Gain", "dB", -24, 24, 0, .1, false},
    AudioFxNumberSpec{"band3.q", "Band 3 Q", "Q", .1, 18, .707, .01, false},
    AudioFxNumberSpec{"band4.frequency", "Band 4 Frequency", "Hz", 20, 20000, 8000, 1, true},
    AudioFxNumberSpec{"band4.gain", "Band 4 Gain", "dB", -24, 24, 0, .1, false},
    AudioFxNumberSpec{"band4.q", "Band 4 Q", "Q", .1, 18, .707, .01, false},
    AudioFxNumberSpec{"output_gain", "Output Gain", "dB", -24, 24, 0, .1, false}};
}
std::span<const AuthoredProperty> audio_fx_properties() noexcept { return properties; }
std::span<const AudioFxNumberSpec> audio_probe_numbers() noexcept { return probe_numbers; }
std::span<const AudioFxNumberSpec> audio_fx_numbers(AudioEffectKind kind) noexcept {
  if (kind == AudioEffectKind::gain) return gain_numbers;
  if (kind == AudioEffectKind::filter) return filter_numbers;
  if (kind == AudioEffectKind::stereo) return stereo_numbers;
  if (kind == AudioEffectKind::eq) return eq_numbers;
  if (kind == AudioEffectKind::wah) return wah_numbers;
  if (kind == AudioEffectKind::compressor) return compressor_numbers;
  if (kind == AudioEffectKind::delay) return delay_numbers;
  if (kind == AudioEffectKind::reverb) return reverb_numbers;
  if (kind == AudioEffectKind::distortion) return distortion_numbers;
  if (kind == AudioEffectKind::chorus) return chorus_numbers;
  if (kind == AudioEffectKind::tremolo) return tremolo_numbers;
  if (kind == AudioEffectKind::phaser) return phaser_numbers;
  if (kind == AudioEffectKind::vibrato) return vibrato_numbers;
  if (kind == AudioEffectKind::gate) return gate_numbers;
  return {};
}
std::span<const AudioFxNumberSpec> audio_chorus_numbers(AudioChorusMode mode) noexcept {
  return mode == AudioChorusMode::flanger ? std::span(flanger_mode_numbers) : std::span(chorus_mode_numbers);
}
} // namespace vecto::core
