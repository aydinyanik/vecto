#include "vecto/core/editorial_audio.hpp"
#include "vecto/core/video_time_map.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/sound_audio_preview.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "editorial_audio_graph.hpp"
#include "editorial_audio_playback.hpp"
#include "vecto/core/audio_stream.hpp"
#include "audio_fx_processor.hpp"
#include "audio_fx_preroll.hpp"
#include "audio_fx_tail.hpp"
#include "audio_fx_dependencies.hpp"
#include "audio_fx_window.hpp"
#include "audio_probe_sampler.hpp"
#include "audio_output_processor.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <array>
#include <map>
#include <stdexcept>
#include <atomic>
#include <mutex>
#include <thread>

namespace vecto::core {
namespace {
using editorial_audio_detail::GraphControlChannel;
template<class T> T graph_sampled(const GraphControlChannel* channel, double frame, T base) noexcept {
  if (channel) if (const auto value = channel->sample(frame)) return static_cast<T>(*value);
  return base;
}
const AnimationTrack* enabled_track(const Document& document, const Uuid& owner, std::string_view property) {
  const auto* track = document.find_raw_only_animation_track(owner, property);
  return track && track->enabled ? track : nullptr;
}
template<class T> T sampled(const AnimationTrack* track, double frame, T base) noexcept {
  if (track) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
struct Gate {
  Uuid owner;
  bool enabled{};
  std::int64_t visibility{};
  const AnimationTrack *enabled_track{}, *visibility_track{};
  const GraphControlChannel *graph_enabled{}, *graph_visibility{};
  unsigned time_depth{};
  bool audible(double frame) const noexcept {
    return graph_sampled(graph_enabled, frame, sampled(enabled_track, frame, enabled)) &&
        graph_sampled(graph_visibility, frame, sampled(visibility_track, frame, visibility)) != static_cast<std::int64_t>(Visibility::off);
  }
};
#include "composition_audio_time.inc"
struct Voice {
  struct GainMeter {
    Uuid tag, effect;
    std::size_t slot{};
    std::shared_ptr<std::atomic<double>> value;
    AudioEffectKind kind{};
  };
  const ImageIntent* image{};
  const AnimationTrack *gain{}, *mute{};
  std::vector<Gate> gates;
  const GraphControlChannel *graph_gain{}, *graph_mute{};
  std::vector<std::shared_ptr<const AudioCompositionTime>> times{};
  std::shared_ptr<const VideoTimeTable> clip_time{};
  double fps{24};
  std::vector<AudioFxControls> fx{};
  double preroll{};
  double tail{};
  std::size_t filters{};
  std::shared_ptr<const AudioFxWindow> window{};
  std::vector<GainMeter> gain_meters{};
};
}
struct EditorialAudioMix::Impl {
  std::shared_ptr<const Document> document;
  double fps{24};
  bool complete{true}, board_visible{true};
  std::vector<Voice> voices;
  editorial_audio_detail::GraphControls graphs;
  Uuid board;
  EditorialAudioPreparation preparation;
  AudioOutputControls output;
};
bool editorial_audio_inputs_match(const Document& prepared, const Document& current) {
  if (&prepared == &current) return true;
  // Graph reads can drive audio from arbitrary artwork properties. Until those
  // dependencies are isolated, keep their existing conservative invalidation.
  if (prepared.id() != current.id() || prepared.has_node_graphs() || current.has_node_graphs()) return false;
  const auto track_matches = [&](const Uuid& owner, std::string_view property) {
    const auto* a = enabled_track(prepared, owner, property);
    const auto* b = enabled_track(current, owner, property);
    return (!a && !b) || (a && b && *a == *b);
  };
  const auto gates_match = [&](Uuid id) {
    for (unsigned depth = 0; depth < 256; ++depth) {
      const auto* a = prepared.object_of(id);
      const auto* b = current.object_of(id);
      if (!a) return !b;
      if (!b || a->enabled != b->enabled || a->visibility != b->visibility ||
          prepared.parent_of(id) != current.parent_of(id) ||
          !track_matches(id, kNodeEnabled) || !track_matches(id, kNodeVisibility)) return false;
      const auto parent = prepared.parent_of(id);
      if (!parent) return true;
      id = *parent;
    }
    return false;
  };
  if (prepared.artboards().size() != current.artboards().size()) return false;
  for (const auto& a : prepared.artboards()) {
    const auto* b = current.find_artboard(a.id);
    if (!b || a.visibility != b->visibility || a.timeline.fps != b->timeline.fps ||
        a.timeline.playback_start != b->timeline.playback_start || a.timeline.playback_end != b->timeline.playback_end ||
        a.audio_output != b->audio_output || !track_matches(a.id, kArtboardAudioLimiter) ||
        !track_matches(a.id, kArtboardAudioCeiling)) return false;
  }
  std::size_t clips{};
  for (const auto& a : prepared.raster.images()) if (has_audio_stream(a)) {
    ++clips;
    const auto* b = current.raster.find_image(a.id);
    if (!b || a.video != b->video || a.audio_source != b->audio_source || a.audio_error != b->audio_error ||
        a.audio_pending != b->audio_pending || !gates_match(a.id) || !audio_fx_inputs_match(prepared, current, a.id)) return false;
    const auto chains = audio_fx_chains(prepared, a.id);
    if (chains != audio_fx_chains(current, a.id)) return false;
    for (const auto& tag : chains) {
      const auto* left = prepared.appearance.find_style_tag(tag);
      const auto* right = current.appearance.find_style_tag(tag);
      if (*left != *right || *audio_fx_definition(prepared, tag) != *audio_fx_definition(current, tag) ||
          !track_matches(a.id, audio_chain_address(tag))) return false;
      for (const auto* document : {&prepared, &current})
        for (const auto& track : document->raw_only_animation_tracks())
          if (track.owner == left->definition && track.property.starts_with("audio_fx.") &&
              !track_matches(track.owner, track.property)) return false;
    }
    for (const auto property : {"clip.gain", "clip.mute", "retime.speed", "retime.source_time"})
      if (!track_matches(a.id, property)) return false;
  }
  if (clips != std::size_t(std::ranges::count_if(current.raster.images(), has_audio_stream))) return false;
  std::size_t compositions{};
  for (const auto& a : prepared.groups()) if (a.composition) {
    ++compositions;
    const auto* b = current.find_group(a.id);
    if (!b || a.composition != b->composition || !gates_match(a.id) || !track_matches(a.id, "composition.playback")) return false;
    for (const auto& property : kCompositionNumbers) if (!track_matches(a.id, property.id)) return false;
  }
  return compositions == std::size_t(std::ranges::count_if(current.groups(), [](const auto& group) { return bool(group.composition); }));
}
std::shared_ptr<const EditorialAudioMix> compile_editorial_audio(const Document& document, const Uuid& board_id, std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Editorial audio preparation cancelled");
  auto result = std::make_shared<EditorialAudioMix>();
  if (std::ranges::none_of(document.raster.images(), has_audio_stream)) return result;
  auto mix = std::make_shared<EditorialAudioMix::Impl>();
  mix->document = std::make_shared<const Document>(document);
  const auto* board = mix->document->find_artboard(board_id);
  if (!board) throw std::runtime_error("Editorial audio artboard is unavailable");
  mix->fps = board->timeline.fps; mix->board_visible = board->visibility != Visibility::off;
  mix->board = board_id;
  mix->output = {board->audio_output, enabled_track(*mix->document, board_id, kArtboardAudioLimiter),
      enabled_track(*mix->document, board_id, kArtboardAudioCeiling), mix->fps};
  std::vector<Gate> gates;
  std::vector<std::shared_ptr<const AudioCompositionTime>> times;
  std::map<std::string,std::shared_ptr<const AudioCompositionTime>> time_maps;
  std::size_t time_bytes{};
  std::vector<std::pair<double, int>> boundaries;
  std::function<void(const Uuid&)> visit = [&](const Uuid& id) {
    const auto* node = mix->document->object_of(id);
    if (!node || gates.size() >= 256) throw std::runtime_error("Editorial audio hierarchy exceeds its depth limit");
    gates.push_back({id, node->enabled, static_cast<std::int64_t>(node->visibility),
        enabled_track(*mix->document, id, kNodeEnabled), enabled_track(*mix->document, id, kNodeVisibility)});
    gates.back().time_depth=unsigned(times.size());
    if (const auto* image = mix->document->raster.find_image(id); image && has_audio_stream(*image) && image->audio_error.empty()) {
      if (mix->voices.size() >= 1024) throw std::runtime_error("Editorial audio supports at most 1024 clips per artboard");
      if (!image->audio_source || (image->audio_source->pcm.empty() && !image->audio_source->stream)) mix->complete = false;
      mix->voices.push_back({image, enabled_track(*mix->document, id, "clip.gain"),
          enabled_track(*mix->document, id, "clip.mute"), gates});
      mix->voices.back().times=times;
      mix->voices.back().fps=mix->document->owning_artboard(id)->timeline.fps;
      auto& voice = mix->voices.back();
      voice.fx = compile_audio_fx(*mix->document, id);
      for (const auto& chain : voice.fx) for (const auto& effect : chain.effects) {
        voice.preroll += audio_effect_preroll(effect.base.kind);
        if (effect.base.kind == AudioEffectKind::compressor || effect.base.kind == AudioEffectKind::gate)
          voice.gain_meters.push_back({chain.tag, effect.base.id, voice.filters, std::make_shared<std::atomic<double>>(0.), effect.base.kind});
        voice.filters += effect.base.kind == AudioEffectKind::filter || effect.base.kind == AudioEffectKind::wah ||
            effect.base.kind == AudioEffectKind::compressor || effect.base.kind == AudioEffectKind::gate || effect.base.kind == AudioEffectKind::delay ||
            effect.base.kind == AudioEffectKind::reverb || effect.base.kind == AudioEffectKind::distortion || effect.base.kind == AudioEffectKind::chorus || effect.base.kind == AudioEffectKind::tremolo || effect.base.kind == AudioEffectKind::phaser || effect.base.kind == AudioEffectKind::vibrato ? 1 :
            effect.base.kind == AudioEffectKind::eq ? kAudioEqBandCount : 0;
      }
      // Varispeed: audio follows the clip's retime mapping sample by sample.
      mix->voices.back().clip_time=VideoTimeTable::compile(*mix->document,*image);
      voice.tail = audio_fx_tail_seconds(voice.fx, voice.clip_time->end() * voice.fps, 48000);
      if(times.empty()) {
        boundaries.emplace_back(image->video->start_seconds, 1);
        boundaries.emplace_back(mix->voices.back().clip_time->end() + voice.tail, -1);
      }
    }
    if(const auto* group=mix->document->find_group(id);group&&group->composition) {
      if(times.size()>=16)throw std::runtime_error("Nested audio exceeds 16 composition levels");
      auto& map=time_maps[id.text()];if(!map)map=compile_audio_time(*mix->document,*group,time_bytes,stop);
      if(map->source->visibility!=Visibility::off){times.push_back(map);for(const auto& child:map->source->children)visit(child);times.pop_back();}
    }
    for (const auto& child : node->children) visit(child);
    gates.pop_back();
  };
  for (const auto& child : board->children) visit(child);
  std::ranges::sort(boundaries);
  int concurrent{};
  for (const auto& [time, delta] : boundaries)
    if ((concurrent += delta) > 32) throw std::runtime_error("Editorial audio supports at most 32 concurrent clips");
  std::vector<editorial_audio_detail::GraphControlTarget> targets;
  std::vector<std::pair<std::int32_t, std::int32_t>> ranges;
  for (const auto& voice : mix->voices) {
    const auto& video = *voice.image->video;
    const auto begin = std::floor(video.start_seconds * voice.fps);
    const auto end = std::ceil((voice.clip_time->end() + voice.tail) * voice.fps);
    if (begin < INT32_MIN || end >= INT32_MAX) throw std::runtime_error("Editorial audio scene-frame range is too large");
    ranges.emplace_back(static_cast<std::int32_t>(begin), static_cast<std::int32_t>(end));
    targets.push_back({voice.image->id, "clip.gain"}); targets.push_back({voice.image->id, "clip.mute"});
    for (const auto& gate : voice.gates) {
      if(const auto* owner=mix->document->owning_artboard(gate.owner))ranges.emplace_back(owner->timeline.playback_start,owner->timeline.playback_end);
      targets.push_back({gate.owner, std::string(kNodeEnabled)}); targets.push_back({gate.owner, std::string(kNodeVisibility)});
    }
  }
  mix->graphs = editorial_audio_detail::prepare_graph_controls(*mix->document, targets, std::move(ranges), stop);
  for (auto& voice : mix->voices) {
    voice.graph_gain = mix->graphs.find(voice.image->id, "clip.gain");
    voice.graph_mute = mix->graphs.find(voice.image->id, "clip.mute");
    for (auto& gate : voice.gates) {
      gate.graph_enabled = mix->graphs.find(gate.owner, kNodeEnabled);
      gate.graph_visibility = mix->graphs.find(gate.owner, kNodeVisibility);
    }
  }
  result->impl_ = std::move(mix);
  return result;
}
std::shared_ptr<const EditorialAudioMix> prepare_editorial_audio(const Document& document, const Uuid& board,
    double seconds, std::shared_ptr<const EditorialAudioMix> previous, std::stop_token stop) {
  if (!std::isfinite(seconds)) throw std::runtime_error("Editorial audio playhead is not finite");
  if (stop.stop_requested()) throw std::runtime_error("Editorial audio preparation cancelled");
  if (previous && previous->impl_ && previous->impl_->board == board &&
      editorial_audio_inputs_match(*previous->impl_->document, document)) return previous;
  auto result = compile_editorial_audio(document, board, stop);
  if (!result->impl_) return result;
  // This freshly compiled Impl has not been published to any consumer yet.
  auto mix = std::const_pointer_cast<EditorialAudioMix::Impl>(result->impl_);
  mix->preparation.start_seconds = seconds; mix->preparation.ahead_seconds = .5;
  struct Preparation {
    Voice* voice{};
    std::vector<std::int64_t> blocks;
    const AudioFxWindow* reuse{};
  };
  std::vector<Preparation> preparations;
  std::size_t control_budget{};
  for (auto& voice : mix->voices) {
    if (voice.fx.empty()) continue;
    const auto& video = *voice.image->video;
    std::vector<std::int64_t> blocks;
    // Use the output sample lattice even through composition speed/loop mappings.
    // Deduplication keeps storage proportional to this half-second window.
    std::optional<std::int64_t> last;
    if (voice.times.empty()) {
      const auto first = std::max(seconds, video.start_seconds);
      const auto end = std::min(seconds + .5 + double(kAudioControlFrames) / 48000., voice.clip_time->end() + voice.tail);
      if (first < end) {
        const auto begin_block = static_cast<std::int64_t>(std::floor(((first - video.start_seconds) * 48000. + 1e-6) / kAudioControlFrames));
        const auto end_block = static_cast<std::int64_t>(std::ceil((end - video.start_seconds) * 48000. / kAudioControlFrames));
        blocks.reserve(static_cast<std::size_t>(end_block - begin_block));
        for (auto block = begin_block; block < end_block; ++block) blocks.push_back(block);
      }
    } else for (unsigned sample = 0; sample <= 24032; ++sample) {
      auto time = seconds + double(sample) / 48000.; bool active = true;
      for (const auto& mapping : voice.times) {
        const auto mapped = mapping->map(time);
        if (!mapped) { active = false; break; }
        time = *mapped;
      }
      if (!active || time < video.start_seconds || time >= voice.clip_time->end() + voice.tail) continue;
      const auto block = static_cast<std::int64_t>(std::floor(((time - video.start_seconds) * 48000. + 1e-6) / kAudioControlFrames));
      if (last != block) { blocks.push_back(block); last = block; }
    }
    if (blocks.empty()) continue;
    std::ranges::sort(blocks); blocks.erase(std::unique(blocks.begin(), blocks.end()), blocks.end());
    const AudioFxWindow* reuse = nullptr;
    if (previous && previous->impl_ && !document.has_node_graphs() &&
        audio_fx_inputs_match(*previous->impl_->document, document, voice.image->id)) {
      for (const auto& old : previous->impl_->voices) if (old.image->id == voice.image->id &&
          old.fps == voice.fps && old.image->video == voice.image->video) { reuse = old.window.get(); break; }
    }
    control_budget += AudioFxWindow::storage_bound(voice.fx, blocks.size());
    if (control_budget > 64 * 1024 * 1024) throw std::runtime_error("Editorial audio control window exceeds 64 MiB");
    preparations.push_back({&voice, std::move(blocks), reuse});
    if (reuse) ++mix->preparation.reused_clips; else ++mix->preparation.prepared_clips;
  }
  // Independent clip controls own their samplers. Bound this synchronous batch
  // to eight workers, leaving CPU capacity for the active audio producers/UI.
  std::atomic_size_t next{};
  std::mutex failure_mutex; std::exception_ptr failure;
  // Clips read the same sampled frames and probe curves; prepare each once.
  const auto frames = std::make_shared<AudioProbeFrames>(*mix->document);
  const auto prepare = [&] {
    try {
      for (auto i = next.fetch_add(1); i < preparations.size(); i = next.fetch_add(1)) {
        const auto& plan = preparations[i]; auto& voice = *plan.voice;
        voice.window = std::make_shared<AudioFxWindow>(*mix->document, voice.image->id, voice.fx,
            voice.image->video->start_seconds, voice.clip_time->end(), voice.fps, plan.blocks, plan.reuse, stop, frames);
      }
    } catch (...) { std::lock_guard lock(failure_mutex); if (!failure) failure = std::current_exception(); }
  };
  const auto workers = std::min<std::size_t>({preparations.size(), 8, std::max(1u, std::thread::hardware_concurrency())});
  {
    std::vector<std::jthread> threads;
    for (std::size_t i = 1; i < workers; ++i) threads.emplace_back(prepare);
    prepare();
  }
  if (failure) std::rethrow_exception(failure);
  for (const auto& plan : preparations) {
    mix->preparation.control_bytes += plan.voice->window->bytes();
    if (mix->preparation.control_bytes > 64 * 1024 * 1024) throw std::runtime_error("Editorial audio control window exceeds 64 MiB");
  }
  return result;
}
EditorialAudioPreparation EditorialAudioMix::preparation() const noexcept { return impl_ ? impl_->preparation : EditorialAudioPreparation{}; }
std::vector<EditorialAudioTailRange> EditorialAudioMix::tail_ranges() const {
  std::vector<EditorialAudioTailRange> result;
  if (impl_) for (const auto& voice : impl_->voices) if (voice.tail > 0.)
    result.push_back({voice.image->id, voice.clip_time->end(), voice.clip_time->end() + voice.tail});
  return result;
}
bool EditorialAudioMix::has_clips() const noexcept { return impl_ && !impl_->voices.empty(); }
bool EditorialAudioMix::complete() const noexcept { return impl_ && impl_->complete; }
bool EditorialAudioMix::streamed() const noexcept {
  return impl_ && std::ranges::any_of(impl_->voices, [](const auto& voice) { return voice.image->audio_source && voice.image->audio_source->stream; });
}
bool EditorialAudioMix::stateful() const noexcept {
  // Even in-memory clips use the worker: the final bus owns look-ahead/history
  // and metering, including when Limiter is currently bypassed.
  return has_clips();
}
void EditorialAudioMix::render(double start, std::span<float> stereo, std::uint32_t rate) const {
  if (!streamed() && !stateful()) { render_impl(start, stereo, rate, nullptr, {}); return; }
  AudioStreamCache cache;
  render(start, stereo, rate, cache);
}
bool EditorialAudioMix::carry_state(const EditorialAudioMix& previous, const AudioStreamCache& source,
    AudioStreamCache& destination, double seconds) const {
  if (!impl_ || !previous.impl_ || impl_->document->id() != previous.impl_->document->id() ||
      impl_->board != previous.impl_->board || !source.covers(seconds) ||
      impl_->voices.size() != previous.impl_->voices.size()) return false;
  if (std::ranges::none_of(impl_->voices, [](const Voice& v) { return v.filters != 0; })) return false;
  const auto old_voice = [&](const Voice& v) {
    return std::ranges::find_if(previous.impl_->voices, [&](const Voice& old) {
      if (old.image->id != v.image->id || old.times.size() != v.times.size()) return false;
      for (std::size_t i = 0; i < v.times.size(); ++i)
        if (old.times[i]->placement->id != v.times[i]->placement->id) return false;
      return true;
    });
  };
  for (const auto& v : impl_->voices) {
    const auto old = old_voice(v);
    if (old == previous.impl_->voices.end() ||
        v.fps != old->fps || v.image->audio_source != old->image->audio_source ||
        v.image->video != old->image->video) return false;
    for (const auto property : {"retime.speed", "retime.source_time"}) {
      const auto* a = enabled_track(*impl_->document, v.image->id, property);
      const auto* b = enabled_track(*previous.impl_->document, v.image->id, property);
      if ((a || b) && (!a || !b || *a != *b)) return false;
    }
    for (std::size_t i = 0; i < v.times.size(); ++i) {
      const auto& a = *v.times[i]; const auto& b = *old->times[i];
      if (a.placement->composition != b.placement->composition || a.fps != b.fps ||
          a.source->timeline != b.source->timeline) return false;
      const auto same = [](const AnimationTrack* x, const AnimationTrack* y) { return (!x && !y) || (x && y && *x == *y); };
      if (!same(a.mode, b.mode)) return false;
      for (std::size_t n = 0; n < a.numbers.size(); ++n) if (!same(a.numbers[n], b.numbers[n])) return false;
    }
  }
  for (const auto& v : impl_->voices) {
    const auto old = old_voice(v); const auto* state = source.find_fx_state(&*old);
    if (!state) continue;
    auto& target = destination.fx_state(impl_, &v, v.filters);
    target.next_seconds = state->next_seconds; target.last_clip = state->last_clip; target.rate = state->rate;
    target.tail_gate = state->tail_gate; target.tail_cut = state->tail_cut;
    std::size_t slot{};
    for (const auto& chain : v.fx) for (const auto& effect : chain.effects) {
      const auto slots = [](AudioEffectKind kind) -> std::size_t {
        return kind == AudioEffectKind::filter || kind == AudioEffectKind::wah || kind == AudioEffectKind::compressor || kind == AudioEffectKind::gate ||
            kind == AudioEffectKind::delay || kind == AudioEffectKind::reverb || kind == AudioEffectKind::distortion || kind == AudioEffectKind::chorus || kind == AudioEffectKind::tremolo || kind == AudioEffectKind::phaser || kind == AudioEffectKind::vibrato ? 1 : kind == AudioEffectKind::eq ? 4 : 0;
      };
      const auto count = slots(effect.base.kind); std::size_t old_slot{}; bool matched{};
      for (const auto& old_chain : old->fx) for (const auto& old_effect : old_chain.effects) {
        if (chain.tag == old_chain.tag && effect.base.id == old_effect.base.id && effect.base.kind == old_effect.base.kind) {
          for (std::size_t i = 0; i < count; ++i) {
            target.filters[slot + i] = state->filters[old_slot + i];
            target.carried.emplace_back(slot + i, state->filters[old_slot + i]);
          }
          matched = true;
        }
        old_slot += slots(old_effect.base.kind);
      }
      if (count && !matched) target.next_seconds = std::numeric_limits<double>::quiet_NaN();
      slot += count;
    }
    if (std::isfinite(target.next_seconds)) target.carried.clear();
  }
  destination.carry_output(source, impl_);
  return true;
}
void EditorialAudioMix::render(double start, std::span<float> stereo, std::uint32_t rate, AudioStreamCache& cache, std::stop_token stop) const {
  if (!impl_) { std::ranges::fill(stereo, 0.f); return; }
  cache.output_processor().render(impl_, impl_->output, start, stereo, rate,
      [&](double seconds, std::span<float> raw) {
        if (stop.stop_requested()) throw std::runtime_error("Editorial audio render cancelled");
        cache.begin_block(); render_impl(seconds, raw, rate, &cache, stop);
      });
}
void EditorialAudioMix::render_impl(double start, std::span<float> stereo, std::uint32_t rate, AudioStreamCache* cache, std::stop_token stop) const {
  std::ranges::fill(stereo, 0.f);
  if (!impl_ || !impl_->board_visible || !rate || !std::isfinite(start)) return;
  const auto frames = stereo.size() / 2;
  const auto start_frame = std::round(start * rate);
  const bool on_grid = std::abs(start * rate - start_frame) < 1e-6;
  for (const auto& voice : impl_->voices) {
    if (cache) cache->begin_voice(&voice);
    const auto& image = *voice.image;
    if (!image.audio_source) continue;
    const auto& video = *image.video;
    const auto& audio = *video.editorial;
    const auto end = voice.clip_time->end();
    const auto first = voice.times.empty()?std::size_t(std::clamp(std::floor((video.start_seconds - start) * rate) - 1., 0., double(frames))):0;
    const auto last = voice.times.empty()?std::size_t(std::clamp(std::ceil((end + voice.tail - start) * rate) + 1., 0., double(frames))):frames;
    if (first >= last) {
      for (const auto& meter : voice.gain_meters) meter.value->store(0., std::memory_order_relaxed);
      continue;
    }
    const bool modulated = std::ranges::any_of(voice.fx, &AudioFxControls::modulated);
    auto* state = (voice.filters || modulated) ? &cache->fx_state(impl_, &voice, voice.filters) : nullptr;
    if (state) {
      std::size_t slot{};
      for (const auto& chain : voice.fx) for (const auto& e : chain.effects) {
        if (e.base.kind == AudioEffectKind::delay) state->filters[slot].delay.prepare(e.delay.capacity_seconds, rate);
        if (e.base.kind == AudioEffectKind::reverb) state->filters[slot].reverb.prepare(rate);
        if (e.base.kind == AudioEffectKind::chorus) state->filters[slot].chorus.prepare(rate);
        if (e.base.kind == AudioEffectKind::vibrato) state->filters[slot].vibrato.prepare(rate);
        slot += e.base.kind == AudioEffectKind::filter || e.base.kind == AudioEffectKind::wah ||
            e.base.kind == AudioEffectKind::compressor || e.base.kind == AudioEffectKind::gate || e.base.kind == AudioEffectKind::delay ||
            e.base.kind == AudioEffectKind::reverb || e.base.kind == AudioEffectKind::distortion || e.base.kind == AudioEffectKind::chorus || e.base.kind == AudioEffectKind::tremolo || e.base.kind == AudioEffectKind::phaser || e.base.kind == AudioEffectKind::vibrato ? 1 :
            e.base.kind == AudioEffectKind::eq ? 4 : 0;
      }
    }
    if (state && state->phases.empty()) {
      state->phases.resize(voice.fx.size());
      for (std::size_t c = 0; c < voice.fx.size(); ++c)
        if (std::ranges::any_of(voice.fx[c].effects, [](const auto& e) {
          return e.base.kind == AudioEffectKind::wah || e.base.kind == AudioEffectKind::distortion || e.base.kind == AudioEffectKind::chorus || e.base.kind == AudioEffectKind::tremolo || e.base.kind == AudioEffectKind::phaser || e.base.kind == AudioEffectKind::vibrato;
        }))
          state->phases[c].resize(voice.fx[c].effects.size());
    }
    if (modulated && state->probes.empty()) {
      state->probes.resize(voice.fx.size());
      for (std::size_t chain = 0; chain < voice.fx.size(); ++chain) if (voice.fx[chain].modulated)
        state->probes[chain] = std::make_shared<AudioProbeSampler>(*impl_->document, image.id, voice.fx[chain].tag,
            video.start_seconds, end, voice.fps);
    }
    auto begin = static_cast<std::int64_t>(first);
    if (state && (state->rate != rate || !std::isfinite(state->next_seconds) ||
        std::abs(state->next_seconds - (start + double(first) / rate)) > .25 / rate)) {
      state->reset();
      // A seek/export range uses the same bounded history and output sample
      // lattice. Controls always use the absolute clip grid, never buffer edges.
      const auto at = start + double(first) / rate;
      const bool warped = !voice.times.empty();
      const auto block = static_cast<std::int64_t>(std::floor(warped ? at * rate : (at - video.start_seconds) * rate / 32.));
      std::int64_t sampled_block = std::numeric_limits<std::int64_t>::min();
      const auto history = audio_fx_preroll(voice.fx, rate, warped ? voice.preroll : at - video.start_seconds, block,
          [&](std::int64_t b, std::span<AudioFxRamp> ramps) {
            if (stop.stop_requested()) throw std::runtime_error("Editorial audio render cancelled");
            if (warped) {
              auto time = double(b) / rate;
              for (const auto& map : voice.times) { const auto t = map->map(time); if (!t) return false; time = *t; }
              if (time < video.start_seconds || time >= end + voice.tail) return false;
              b = static_cast<std::int64_t>(std::floor(((time - video.start_seconds) * rate + 1e-6) / 32.));
            }
            if (b == sampled_block) return true;
            sampled_block = b;
            if (rate == 48000 && voice.window && voice.window->read(b, ramps)) return true;
            const auto frame = (video.start_seconds + double(b * 32) / rate) * voice.fps;
            for (std::size_t c = 0; c < ramps.size(); ++c)
              ramps[c] = voice.fx[c].ramp(frame, 32. * voice.fps / rate, b <= 0, rate,
                  modulated ? state->probes[c].get() : nullptr, state->phases[c], stop, false);
            return true;
          }, warped ? 1 : 32);
      begin -= static_cast<std::int64_t>(std::ceil(history * rate));
      if (voice.times.empty()) begin = std::max(begin, static_cast<std::int64_t>(std::ceil((video.start_seconds - start) * rate - 1e-6)));
      cache->record_preroll(static_cast<std::uint64_t>(static_cast<std::int64_t>(first) - begin));
    }
    double control_index = -1.;
    std::array<AudioFxRamp, kAudioChainLimit> fx_ramps;
    const auto smoothing = 1. - std::exp(-1. / (.001 * rate));
    for (auto i = begin; i < static_cast<std::int64_t>(last); ++i) {
      if (state && i == static_cast<std::int64_t>(first) && !state->carried.empty()) {
        for (const auto& [slot, filter] : state->carried) state->filters[slot] = filter;
        state->carried.clear();
      }
      if ((i % 1024) == 0 && stop.stop_requested()) throw std::runtime_error("Editorial audio render cancelled");
      // Look-ahead pages include negative history at clip start. Compute the
      // absolute lattice before mapping so roundoff cannot turn frame zero into
      // a negative time (or shift a half-open end by one sample).
      auto seconds = on_grid ? (start_frame + double(i)) / rate : std::fma(double(i), 1. / rate, start);
      std::array<double,17> gate_frames{};gate_frames[0]=seconds*impl_->fps;bool active=true;
      for(std::size_t t=0;t<voice.times.size();++t){const auto mapped=voice.times[t]->map(seconds);if(!mapped){active=false;break;}
        seconds=*mapped;gate_frames[t+1]=seconds*voice.times[t]->source->timeline.fps;}
      if(!active) { if (state && state->last_clip >= 0.) state->reset(); control_index = -1.; continue; }
      const auto source = voice.clip_time->source(seconds);
      const bool tail = !source && seconds >= end && seconds < end + voice.tail;
      if (!source && !tail) { if (state && state->last_clip >= 0.) state->reset(); control_index = -1.; continue; }
      // A composition loop or clip re-entry starts a fresh history; linked
      // definitions never share integrators between placements.
      if (state) {
        if (seconds < state->last_clip) { state->reset(); control_index = -1.; }
        state->last_clip = seconds;
      }
      const auto frame = seconds * voice.fps;
      auto gain = graph_sampled(voice.graph_gain, frame, sampled(voice.gain, frame, audio.gain));
      if (!std::isfinite(gain) || gain < 0 || gain > 4) gain = audio.gain;
      // Absolute clip-presentation sample grid, independent of callback/export
      // block boundaries and source retiming. The tolerance only repairs floating
      // point roundoff at exact sample boundaries (well below a sample).
      auto clip_sample = (seconds - video.start_seconds) * rate;
      const auto nearest_sample = std::round(clip_sample);
      if (std::abs(clip_sample - nearest_sample) < 1e-6) clip_sample = nearest_sample;
      const auto block = std::floor((clip_sample + 1e-6) / kAudioControlFrames);
      if (block != control_index) {
        control_index = block;
        const auto control_frame = (video.start_seconds + block * kAudioControlFrames / rate) * voice.fps;
        // Gain amplitude interpolates between control points. Step Enabled
        // changes crossfade dry/wet causally over one block; clip start uses
        // the authored state. Reconstructing both endpoints also makes seeks
        // and arbitrary callback partitions identical to offline rendering.
        if (!(rate == 48000 && voice.window && voice.window->read(static_cast<std::int64_t>(block), std::span(fx_ramps).first(voice.fx.size()))))
          for (std::size_t chain = 0; chain < voice.fx.size(); ++chain)
            fx_ramps[chain] = voice.fx[chain].ramp(control_frame, double(kAudioControlFrames) / rate * voice.fps, block == 0., rate,
                modulated ? state->probes[chain].get() : nullptr,
                state ? std::span(state->phases[chain]) : std::span<AudioWahPhase>{}, stop);
      }
      const auto sample = source ? (cache ? cache->sample(*image.audio_source, *source, stop) : sound_pcm_at(*image.audio_source, *source)) :
          std::array<float, 2>{};
      const auto output = process_audio_fx(std::span(fx_ramps).first(voice.fx.size()),
          {sample[0] * gain, sample[1] * gain},
          std::clamp((clip_sample - block * kAudioControlFrames) / kAudioControlFrames, 0., 1.), smoothing, state);
      const bool audible = !graph_sampled(voice.graph_mute, frame, sampled(voice.mute, frame, audio.muted)) &&
          std::ranges::all_of(voice.gates, [&](const Gate& gate) { return gate.audible(gate_frames[gate.time_depth]); });
      double gate = audible ? 1. : 0.;
      if (tail && state) {
        // Once cut during a tail, reopening a gate cannot resurrect old echoes.
        state->tail_cut |= !audible;
        state->tail_gate = std::max(0., state->tail_gate - (state->tail_cut ? 1./kAudioControlFrames : 0.));
        gate = state->tail_gate * std::clamp((end + voice.tail - seconds) * rate / kAudioControlFrames, 0., 1.);
      } else if (state) state->tail_gate = gate;
      if (i < static_cast<std::int64_t>(first) || gate == 0.) continue;
      for (unsigned channel = 0; channel < 2; ++channel) stereo[std::size_t(i) * 2 + channel] += float(output[channel] * gate);
    }
    if (state) { state->next_seconds = start + double(last) / rate; state->rate = rate; }
    if (state) for (const auto& meter : voice.gain_meters)
      meter.value->store(meter.kind == AudioEffectKind::gate ? state->filters[meter.slot].gate.gain_reduction_db :
          state->filters[meter.slot].compressor.gain_reduction_db, std::memory_order_relaxed);
  }
  // Unlimited sum, including nested artboards. Only the requested top-level
  // artboard's AudioOutputProcessor applies limiting and the final clamp.
}
EditorialAudioCursor::EditorialAudioCursor() = default;
EditorialAudioCursor::~EditorialAudioCursor() = default;
EditorialAudioStreamStatus EditorialAudioCursor::stream_status() const { return streaming_ ? streaming_->status() : EditorialAudioStreamStatus{}; }
double EditorialAudioMix::compressor_gain_reduction(const AudioFxSelection& selection) const noexcept {
  static_assert(std::atomic<double>::is_always_lock_free);
  if (impl_) for (const auto& voice : impl_->voices) if (voice.image->id == selection.owner)
    for (const auto& meter : voice.gain_meters) if (meter.kind == AudioEffectKind::compressor && meter.tag == selection.chain && meter.effect == selection.effect)
      return meter.value->load(std::memory_order_relaxed);
  return 0.;
}
double EditorialAudioCursor::compressor_gain_reduction(const AudioFxSelection& selection) const noexcept {
  return mix_ ? mix_->compressor_gain_reduction(selection) : 0.;
}
double EditorialAudioMix::gate_gain_reduction(const AudioFxSelection& selection) const noexcept {
  if (impl_) for (const auto& voice : impl_->voices) if (voice.image->id == selection.owner)
    for (const auto& meter : voice.gain_meters) if (meter.kind == AudioEffectKind::gate && meter.tag == selection.chain && meter.effect == selection.effect)
      return meter.value->load(std::memory_order_relaxed);
  return 0.;
}
double EditorialAudioCursor::gate_gain_reduction(const AudioFxSelection& selection) const noexcept {
  return mix_ ? mix_->gate_gain_reduction(selection) : 0.;
}
AudioOutputStatus EditorialAudioCursor::output_status() const noexcept {
  return streaming_ ? streaming_->output_status() : AudioOutputStatus{};
}
void EditorialAudioCursor::follow(std::shared_ptr<const EditorialAudioMix> mix, double seconds, bool playing) {
  if (!mix || !mix->has_clips() || !std::isfinite(seconds)) { clear(); return; }
  if (streaming_ || mix->streamed() || mix->stateful() || mix->preparation().ahead_seconds > 0) {
    if (!streaming_) streaming_ = std::make_unique<EditorialAudioPlayback>();
    streaming_->follow(mix, seconds, playing);
    mix_ = std::move(mix); previous_mix_.reset(); return;
  }
  const bool changed = mix != mix_;
  const auto position = origin_ + double(sample_clock_) / rate_;
  const bool seek = !initialized_ || playing != playing_ ||
      (playing ? std::abs(seconds - position) > .08 : seconds != last_time_);
  if (seek) { origin_ = seconds; sample_clock_ = 0; }
  if (seek) { previous_mix_.reset(); transition_left_ = 0; }
  else if (changed && playing && mix_) { previous_mix_ = mix_; transition_left_ = kAudioControlFrames; }
  // A replacement mix (or the first prepared mix) is not a scrub gesture.
  // Only transport movement may automatically audition a paused frame.
  if (!playing && (seek || changed)) scrub_left_ = initialized_ && seconds != last_time_ ? .08 : 0.;
  mix_ = std::move(mix); last_time_ = seconds; playing_ = playing; initialized_ = true;
}
void EditorialAudioCursor::clear() noexcept {
  if (streaming_) streaming_->clear();
  mix_.reset(); initialized_ = playing_ = false; sample_clock_ = 0; scrub_left_ = 0;
  previous_mix_.reset(); transition_left_ = 0;
}
void EditorialAudioCursor::audition(double seconds, double length) noexcept {
  if (streaming_) { streaming_->audition(seconds, length); return; }
  if (!mix_ || playing_ || !std::isfinite(seconds) || !std::isfinite(length) || length <= 0) return;
  origin_ = seconds; sample_clock_ = 0; scrub_left_ = std::min(length, 600.);
}
void EditorialAudioCursor::render(std::span<float> stereo, std::uint32_t rate) noexcept {
  if (streaming_) { streaming_->render(stereo, rate); return; }
  if (!mix_ || !rate || (!playing_ && scrub_left_ <= 0)) { std::ranges::fill(stereo, 0.f); return; }
  if (rate != rate_) { origin_ += double(sample_clock_) / rate_; sample_clock_ = 0; rate_ = rate; }
  const auto frames = stereo.size() / 2;
  const auto count = playing_ ? frames : std::min(frames, std::size_t(std::ceil(scrub_left_ * rate)));
  mix_->render(origin_ + double(sample_clock_) / rate, stereo.first(count * 2), rate);
  if (previous_mix_ && transition_left_) {
    const auto blend_count = std::min(count, std::size_t(transition_left_));
    std::array<float, kAudioControlFrames * 2> previous{};
    previous_mix_->render(origin_ + double(sample_clock_) / rate, std::span(previous).first(blend_count * 2), rate);
    for (std::size_t i = 0; i < blend_count; ++i) {
      const auto t = float(kAudioControlFrames - transition_left_ + i) / kAudioControlFrames;
      for (unsigned c = 0; c < 2; ++c) stereo[i * 2 + c] = std::lerp(previous[i * 2 + c], stereo[i * 2 + c], t);
    }
    transition_left_ -= static_cast<std::uint32_t>(blend_count);
    if (!transition_left_) previous_mix_.reset();
  }
  std::ranges::fill(stereo.subspan(count * 2), 0.f);
  sample_clock_ += count; scrub_left_ = std::max(0., scrub_left_ - double(count) / rate);
}
} // namespace vecto::core
