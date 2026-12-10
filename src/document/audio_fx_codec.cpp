#include "audio_fx_codec.hpp"
#include "serialization_json_value.hpp"
#include <iomanip>
#include <cmath>
#include <type_traits>
#include <ostream>

namespace vecto::core {
namespace {
constexpr std::array wah_members{&AudioWahParameters::position, &AudioWahParameters::low_frequency,
    &AudioWahParameters::high_frequency, &AudioWahParameters::resonance, &AudioWahParameters::rate,
    &AudioWahParameters::depth, &AudioWahParameters::stereo_phase, &AudioWahParameters::sensitivity,
    &AudioWahParameters::attack, &AudioWahParameters::release, &AudioWahParameters::mix};
}
void write_audio_fx(std::ostream& out, const std::optional<AudioFxChain>& tag, const WriteAudioFields& fields) {
  if (!tag) return;
  out << ",\"audio_fx\":{\"effects\":[" << std::setprecision(17);
  for (std::size_t i = 0; i < tag->effects.size(); ++i) {
    const auto& e = tag->effects[i];
    if (i) out << ',';
    out << "{\"id\":\"" << e.id.text() << "\",\"kind\":" << int(e.kind)
        << ",\"enabled\":" << (e.enabled ? "true" : "false");
    if (e.kind == AudioEffectKind::gain) out << ",\"gain\":" << e.gain_db;
    else if (e.kind == AudioEffectKind::filter)
      out << ",\"mode\":" << int(e.filter_mode) << ",\"cutoff\":" << e.cutoff_hz << ",\"resonance\":" << e.resonance_q;
    else if (e.kind == AudioEffectKind::stereo) out << ",\"balance\":" << e.balance_percent << ",\"width\":" << e.width_percent;
    else if (e.kind == AudioEffectKind::eq) {
      out << ",\"output_gain\":" << e.output_gain_db << ",\"bands\":[";
      for (std::size_t b = 0; b < e.eq_bands.size(); ++b) {
        const auto& band = e.eq_bands[b];
        if (b) out << ',';
        out << "{\"type\":" << int(band.type) << ",\"frequency\":" << band.frequency_hz
            << ",\"gain\":" << band.gain_db << ",\"q\":" << band.q << ",\"enabled\":" << (band.enabled ? "true" : "false") << '}';
      }
      out << ']';
    }
    if (e.kind == AudioEffectKind::wah) {
      out << ",\"wah.mode\":" << int(e.wah.mode);
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < wah_members.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.wah.*wah_members[n];
    }
    if (e.kind == AudioEffectKind::gate) {
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioGateMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.gate.*kAudioGateMembers[n];
    }
    if (e.kind == AudioEffectKind::compressor) {
      out << ",\"compressor.detection\":" << int(e.compressor.detection)
          << ",\"compressor.stereo_link\":" << (e.compressor.stereo_link ? "true" : "false");
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioCompressorMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.compressor.*kAudioCompressorMembers[n];
    }
    if (e.kind == AudioEffectKind::delay) {
      out << ",\"delay.division\":" << int(e.delay.division)
          << ",\"delay.sync\":" << (e.delay.sync ? "true" : "false")
          << ",\"delay.ping_pong\":" << (e.delay.ping_pong ? "true" : "false");
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioDelayMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.delay.*kAudioDelayMembers[n];
    }
    if (e.kind == AudioEffectKind::reverb) {
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioReverbMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.reverb.*kAudioReverbMembers[n];
    }
    if (e.kind == AudioEffectKind::distortion) {
      out << ",\"distortion.type\":" << int(e.distortion.type);
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioDistortionMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.distortion.*kAudioDistortionMembers[n];
    }
    if (e.kind == AudioEffectKind::chorus) {
      out << ",\"chorus.mode\":" << int(e.chorus.mode) << ",\"chorus.voices\":" << e.chorus.voices;
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioChorusMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.chorus.*kAudioChorusMembers[n];
    }
    if (e.kind == AudioEffectKind::tremolo) {
      out << ",\"tremolo.mode\":" << int(e.tremolo.mode) << ",\"tremolo.shape\":" << int(e.tremolo.shape)
          << ",\"tremolo.sync\":" << (e.tremolo.sync ? "true" : "false") << ",\"tremolo.division\":" << int(e.tremolo.division);
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioTremoloMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.tremolo.*kAudioTremoloMembers[n];
    }
    if (e.kind == AudioEffectKind::phaser) {
      out << ",\"phaser.stages\":" << int(e.phaser.stages) << ",\"phaser.sync\":" << (e.phaser.sync ? "true" : "false")
          << ",\"phaser.division\":" << int(e.phaser.division);
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioPhaserMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.phaser.*kAudioPhaserMembers[n];
    }
    if (e.kind == AudioEffectKind::vibrato) {
      out << ",\"vibrato.shape\":" << int(e.vibrato.shape) << ",\"vibrato.sync\":" << (e.vibrato.sync ? "true" : "false")
          << ",\"vibrato.division\":" << int(e.vibrato.division);
      const auto specs = audio_fx_numbers(e.kind);
      for (std::size_t n = 0; n < kAudioVibratoMembers.size(); ++n)
        out << ",\"" << specs[n].member << "\":" << e.vibrato.*kAudioVibratoMembers[n];
    }
    out << ",\"fields\":";
    fields(e);
    out << '}';
  }
  out << "]}";
}
bool read_audio_fx(const Json& node, std::optional<AudioFxChain>& result, std::string& error, const ReadAudioFields& fields) {
  const auto* json = node.member("audio_fx");
  if (!json) return true;
  const auto member = [](const Json& object, const char* key, Json::Kind kind) {
    const auto* value = object.member(key);
    return value && value->kind == kind ? value : nullptr;
  };
  const auto invalid = [&] { error = "Invalid Audio FX tag"; return false; };
  const auto* effects = member(*json, "effects", Json::Kind::array);
  if (json->kind != Json::Kind::object || !effects || effects->array.size() > kAudioEffectLimit)
    return invalid();
  AudioFxChain tag;
  for (const auto& item : effects->array) {
    const auto* effect_id = member(item, "id", Json::Kind::string);
    const auto* effect_enabled = member(item, "enabled", Json::Kind::boolean);
    const auto* kind = member(item, "kind", Json::Kind::number);
    if (!effect_id || !effect_enabled || !kind ||
        !std::isfinite(kind->number) || kind->number < 0 || kind->number > int(AudioEffectKind::gate) ||
        std::floor(kind->number) != kind->number) return invalid();
    AudioEffect effect{Uuid{effect_id->string}, static_cast<AudioEffectKind>(int(kind->number)), effect_enabled->boolean};
    if (effect.kind == AudioEffectKind::gate) {
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioGateMembers.size(); ++n) {
        const auto* value = member(item, specs[n].member.data(), Json::Kind::number);
        if (!value || !std::isfinite(value->number) || value->number < specs[n].minimum || value->number > specs[n].maximum) return invalid();
        effect.gate.*kAudioGateMembers[n] = value->number;
      }
    }
    if (effect.kind == AudioEffectKind::vibrato) {
      const auto integer = [&](const char* key, double maximum) -> const Json* {
        const auto* value = member(item, key, Json::Kind::number);
        return value && std::isfinite(value->number) && value->number >= 0. && value->number <= maximum &&
            std::floor(value->number) == value->number ? value : nullptr;
      };
      const auto* shape = integer("vibrato.shape", 1);
      const auto* division = integer("vibrato.division", 14);
      const auto* sync = member(item, "vibrato.sync", Json::Kind::boolean);
      if (!shape || !division || !sync) return invalid();
      effect.vibrato.shape = static_cast<AudioTremoloShape>(int(shape->number));
      effect.vibrato.division = static_cast<AudioDelayDivision>(int(division->number)); effect.vibrato.sync = sync->boolean;
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioVibratoMembers.size(); ++n) {
        const auto* value = member(item, specs[n].member.data(), Json::Kind::number);
        if (!value || !std::isfinite(value->number) || value->number < specs[n].minimum || value->number > specs[n].maximum) return invalid();
        effect.vibrato.*kAudioVibratoMembers[n] = value->number;
      }
    }
    if (effect.kind == AudioEffectKind::phaser) {
      const auto integer = [&](const char* key, double maximum) -> const Json* {
        const auto* value = member(item, key, Json::Kind::number);
        return value && std::isfinite(value->number) && value->number >= 0. && value->number <= maximum &&
            std::floor(value->number) == value->number ? value : nullptr;
      };
      const auto* stages = integer("phaser.stages", 4);
      const auto* division = integer("phaser.division", 14);
      const auto* sync = member(item, "phaser.sync", Json::Kind::boolean);
      if (!stages || !division || !sync) return invalid();
      effect.phaser.stages = static_cast<AudioPhaserStages>(int(stages->number));
      effect.phaser.division = static_cast<AudioDelayDivision>(int(division->number)); effect.phaser.sync = sync->boolean;
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioPhaserMembers.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        if (!number) return invalid();
        effect.phaser.*kAudioPhaserMembers[n] = number->number;
      }
    }
    if (effect.kind == AudioEffectKind::tremolo) {
      const auto integer = [&](const char* key, double maximum) -> const Json* {
        const auto* value = member(item, key, Json::Kind::number);
        return value && std::isfinite(value->number) && value->number >= 0. && value->number <= maximum &&
            std::floor(value->number) == value->number ? value : nullptr;
      };
      const auto* mode = integer("tremolo.mode", 1);
      const auto* shape = integer("tremolo.shape", 4);
      const auto* division = integer("tremolo.division", 14);
      const auto* sync = member(item, "tremolo.sync", Json::Kind::boolean);
      if (!mode || !shape || !division || !sync) return invalid();
      effect.tremolo.mode = static_cast<AudioTremoloMode>(int(mode->number));
      effect.tremolo.shape = static_cast<AudioTremoloShape>(int(shape->number));
      effect.tremolo.division = static_cast<AudioDelayDivision>(int(division->number)); effect.tremolo.sync = sync->boolean;
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioTremoloMembers.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        if (!number) return invalid();
        effect.tremolo.*kAudioTremoloMembers[n] = number->number;
      }
    }
    if (effect.kind == AudioEffectKind::chorus) {
      const auto* mode = member(item, "chorus.mode", Json::Kind::number);
      const auto* voices = member(item, "chorus.voices", Json::Kind::number);
      if (!mode || (mode->number != 0. && mode->number != 1.) || !voices || !std::isfinite(voices->number) ||
          voices->number < 1. || voices->number > 4. || std::floor(voices->number) != voices->number) return invalid();
      effect.chorus.mode = static_cast<AudioChorusMode>(int(mode->number));
      effect.chorus.voices = static_cast<std::int64_t>(voices->number);
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioChorusMembers.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        if (!number) return invalid();
        effect.chorus.*kAudioChorusMembers[n] = number->number;
      }
    }
    if (effect.kind == AudioEffectKind::reverb) {
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioReverbMembers.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        if (!number) return invalid();
        effect.reverb.*kAudioReverbMembers[n] = number->number;
      }
    }
    if (effect.kind == AudioEffectKind::gain) {
      const auto* gain = member(item, "gain", Json::Kind::number);
      if (!gain) return invalid();
      effect.gain_db = gain->number;
    } else if (effect.kind == AudioEffectKind::filter) {
      const auto* mode = member(item, "mode", Json::Kind::number);
      const auto* cutoff = member(item, "cutoff", Json::Kind::number);
      const auto* resonance = member(item, "resonance", Json::Kind::number);
      if (!mode || !cutoff || !resonance || (mode->number != 0 && mode->number != 1)) return invalid();
      effect.filter_mode = static_cast<AudioFilterMode>(int(mode->number));
      effect.cutoff_hz = cutoff->number; effect.resonance_q = resonance->number;
    } else if (effect.kind == AudioEffectKind::stereo) {
      const auto* balance = member(item, "balance", Json::Kind::number);
      const auto* width = member(item, "width", Json::Kind::number);
      if (!balance || !width) return invalid();
      effect.balance_percent = balance->number; effect.width_percent = width->number;
    } else if (effect.kind == AudioEffectKind::eq) {
      const auto* output = member(item, "output_gain", Json::Kind::number);
      const auto* bands = member(item, "bands", Json::Kind::array);
      if (!output || !bands || bands->array.size() != kAudioEqBandCount) return invalid();
      effect.output_gain_db = output->number;
      for (std::size_t b = 0; b < kAudioEqBandCount; ++b) {
        const auto& band_json = bands->array[b];
        const auto* type = member(band_json, "type", Json::Kind::number);
        const auto* frequency = member(band_json, "frequency", Json::Kind::number);
        const auto* gain = member(band_json, "gain", Json::Kind::number);
        const auto* q = member(band_json, "q", Json::Kind::number);
        const auto* enabled = member(band_json, "enabled", Json::Kind::boolean);
        if (!type || !frequency || !gain || !q || !enabled || !std::isfinite(type->number) ||
            type->number < 0 || type->number > int(AudioEqType::notch) || std::floor(type->number) != type->number) return invalid();
        effect.eq_bands[b] = {static_cast<AudioEqType>(int(type->number)), frequency->number, gain->number, q->number, enabled->boolean};
      }
    }
    if (effect.kind == AudioEffectKind::wah) {
      const auto* mode = member(item, "wah.mode", Json::Kind::number);
      if (!mode || !std::isfinite(mode->number) || mode->number < 0 || mode->number > 2 ||
          std::floor(mode->number) != mode->number) return invalid();
      effect.wah.mode = static_cast<AudioWahMode>(int(mode->number));
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < wah_members.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        if (!number) return invalid();
        effect.wah.*wah_members[n] = number->number;
      }
    }
    if (effect.kind == AudioEffectKind::compressor) {
      const auto* detection = member(item, "compressor.detection", Json::Kind::number);
      const auto* link = member(item, "compressor.stereo_link", Json::Kind::boolean);
      if (!detection || (detection->number != 0 && detection->number != 1) || !link) return invalid();
      effect.compressor.detection = static_cast<AudioCompressorDetection>(int(detection->number));
      effect.compressor.stereo_link = link->boolean;
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioCompressorMembers.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        if (!number) return invalid();
        effect.compressor.*kAudioCompressorMembers[n] = number->number;
      }
    }
    if (effect.kind == AudioEffectKind::delay) {
      const auto* division = member(item, "delay.division", Json::Kind::number);
      const auto* sync = member(item, "delay.sync", Json::Kind::boolean);
      const auto* ping = member(item, "delay.ping_pong", Json::Kind::boolean);
      if (!division || !sync || !ping || !std::isfinite(division->number) || division->number < 0 ||
          division->number > 14 || std::floor(division->number) != division->number) return invalid();
      effect.delay.division = static_cast<AudioDelayDivision>(int(division->number));
      effect.delay.sync = sync->boolean; effect.delay.ping_pong = ping->boolean;
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioDelayMembers.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        if (!number) return invalid();
        effect.delay.*kAudioDelayMembers[n] = number->number;
      }
    }
    if (effect.kind == AudioEffectKind::distortion) {
      const auto* type = member(item, "distortion.type", Json::Kind::number);
      if (!type || !std::isfinite(type->number) || type->number < 0 ||
          type->number > int(AudioDistortionType::rate_reduction) || std::floor(type->number) != type->number) return invalid();
      effect.distortion.type = static_cast<AudioDistortionType>(int(type->number));
      const auto specs = audio_fx_numbers(effect.kind);
      for (std::size_t n = 0; n < kAudioDistortionMembers.size(); ++n) {
        const auto* number = member(item, specs[n].member.data(), Json::Kind::number);
        // AFX-010a documents have neither Bits nor Rate. Their original Types
        // retain their ordinals and the new, inactive controls use defaults.
        if (!number && !item.object.contains(std::string(specs[n].member)) && n >= 5) continue;
        if (!number) return invalid();
        effect.distortion.*kAudioDistortionMembers[n] = number->number;
      }
    }
    if (!fields(item, effect)) return invalid();
    tag.effects.push_back(effect);
  }
  if (!valid_audio_fx(tag)) return invalid();
  result = std::move(tag);
  return true;
}
namespace {
void write_audio_probe(std::ostream& out, const AudioCurveProbe& probe, const std::function<std::string(std::string_view)>& escape) {
  out << "{\"id\":\"" << probe.id.text() << "\",\"name\":\"" << escape(probe.name) << "\",\"curve\":";
  if (probe.curve) out << '"' << probe.curve->text() << '"';
  else out << "null";
  out << std::setprecision(17) << ",\"start\":" << probe.start << ",\"end\":" << probe.end
      << ",\"offset\":" << probe.offset << ",\"direction\":" << int(probe.direction)
      << ",\"laps\":" << probe.laps << ",\"timing\":" << int(probe.timing)
      << ",\"laps_per\":" << int(probe.laps_per) << ",\"interpolation\":" << int(probe.interpolation)
      << ",\"beat_source\":";
  if (probe.beat_source) out << '"' << probe.beat_source->text() << '"';
  else out << "null";
  out << '}';
}
bool read_audio_probe(const Json& node, AudioCurveProbe& probe, std::string& error) {
  const auto* p = &node;
  const auto* id = p->member("id");
  const auto* name = p->member("name");
  const auto* curve = p->member("curve");
  const auto* start = p->member("start");
  const auto* end = p->member("end");
  const auto* offset = p->member("offset");
  const auto* direction = p->member("direction");
  if (p->kind != Json::Kind::object || !id || id->kind != Json::Kind::string || !name || name->kind != Json::Kind::string ||
      !curve || !start || !end || !offset || !direction ||
      start->kind != Json::Kind::number || end->kind != Json::Kind::number || offset->kind != Json::Kind::number ||
      direction->kind != Json::Kind::number || (direction->number != 0 && direction->number != 1) ||
      (curve->kind != Json::Kind::null && curve->kind != Json::Kind::string)) {
    error = "Invalid Audio FX curve probe"; return false;
  }
  if (curve->kind == Json::Kind::string) probe.curve = Uuid{curve->string};
  probe.id = Uuid{id->string}; probe.name = name->string;
  probe.start = start->number; probe.end = end->number; probe.offset = offset->number;
  probe.direction = static_cast<AudioProbeDirection>(int(direction->number));
  const auto mode = [&](const char* member, auto& target, int maximum) {
    const auto* value = p->member(member);
    if (!value) return true;
    if (value->kind != Json::Kind::number || !std::isfinite(value->number) || value->number < 0 ||
        value->number > maximum || std::floor(value->number) != value->number) return false;
    target = static_cast<std::remove_reference_t<decltype(target)>>(int(value->number));
    return true;
  };
  if (!mode("timing", probe.timing, 1) || !mode("laps_per", probe.laps_per, 1) ||
      !mode("interpolation", probe.interpolation, 2)) { error = "Invalid Audio FX probe mode"; return false; }
  if (const auto* laps = p->member("laps")) {
    if (laps->kind != Json::Kind::number) { error = "Invalid Audio FX probe Laps"; return false; }
    probe.laps = laps->number;
  }
  if (const auto* source = p->member("beat_source")) {
    if (source->kind == Json::Kind::string) probe.beat_source = Uuid{source->string};
    else if (source->kind != Json::Kind::null) { error = "Invalid Audio FX probe beat source"; return false; }
  }
  if (!valid_audio_probe(probe)) { error = "Invalid Audio FX curve probe values"; return false; }
  return true;
}
}
void write_audio_probes(std::ostream& out, std::span<const AudioCurveProbe> probes,
                        const std::function<std::string(std::string_view)>& escape) {
  out << ",\"audio_probes\":[";
  for (std::size_t i = 0; i < probes.size(); ++i) {
    if (i) out << ',';
    write_audio_probe(out, probes[i], escape);
  }
  out << ']';
}
bool read_audio_probes(const Json& node, std::vector<AudioCurveProbe>& probes, std::string& error) {
  probes.clear();
  const auto* list = node.member("audio_probes");
  if (!list) return true;
  if (list->kind != Json::Kind::array || list->array.size() > kAudioProbeLimit) {
    error = "Invalid clip Curve Probes list"; return false;
  }
  for (const auto& value : list->array) {
    AudioCurveProbe probe;
    if (!read_audio_probe(value, probe, error)) return false;
    probes.push_back(std::move(probe));
  }
  return true;
}
} // namespace vecto::core
