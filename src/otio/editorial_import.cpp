#include "editorial_common.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <cctype>

namespace vecto::otio {
using namespace detail;
namespace {
void bounded_json(std::string_view text, std::stop_token stop) {
  if (text.empty() || text.size() > 32 * 1024 * 1024) throw std::runtime_error("OTIO file exceeds the 32 MiB limit or is empty");
  unsigned depth{}; bool quoted{}, escaped{};
  for (std::size_t i = 0; i < text.size(); ++i) {
    if ((i & 4095) == 0 && stop.stop_requested()) throw std::runtime_error("Cancelled");
    const char c = text[i];
    if (quoted) { if (escaped) escaped = false; else if (c == '\\') escaped = true; else if (c == '"') quoted = false; }
    else if (c == '"') quoted = true;
    else if (c == '{' || c == '[') { if (++depth > 64) throw std::runtime_error("OTIO nesting exceeds 64 levels"); }
    else if (c == '}' || c == ']') { if (!depth) throw std::runtime_error("Unbalanced OTIO JSON"); --depth; }
  }
}
std::string locator(std::string url, const std::filesystem::path& source) {
  if (url.empty()) return "missing-media";
  const bool file = url.starts_with("file:");
  if (!file && url.find("://") != std::string::npos) return url;
  if (file) {
    url.erase(0, 5);
    if (url.starts_with("//localhost/")) url.erase(0, 11);
    else if (url.starts_with("///")) url.erase(0, 2);
    else if (url.starts_with("//")) return "file:" + url; // Remote authority: retain, never fetch.
  }
  std::string decoded;
  const auto hex = [](char c) -> int { if (c >= '0' && c <= '9') return c-'0'; c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return c >= 'a' && c <= 'f' ? c-'a'+10 : -1; };
  for (std::size_t i = 0; i < url.size(); ++i) {
    if (url[i] == '%' && i + 2 < url.size() && hex(url[i+1]) >= 0 && hex(url[i+2]) >= 0) {
      const char c = static_cast<char>(hex(url[i+1])*16 + hex(url[i+2]));
      if (!c) throw std::runtime_error("NUL in OTIO media URL");
      decoded += c; i += 2;
    } else decoded += url[i];
  }
#ifdef _WIN32
  if (file && decoded.size() > 3 && decoded[0] == '/' && decoded[2] == ':') decoded.erase(0, 1);
#else
  if (decoded.size() > 2 && decoded[1] == ':') return decoded; // Foreign absolute path remains relinkable.
#endif
  auto path = std::filesystem::path(std::u8string(decoded.begin(), decoded.end()));
  if (path.is_relative()) path = source.parent_path() / path;
  return utf8(std::filesystem::absolute(path).lexically_normal());
}
void supported_item(const sdk::Item& item, core::EditorialImport& result, bool warped = false) {
  if (!warped && !item.effects().empty()) throw std::runtime_error(item.name() + ": effects on gaps, tracks and timelines require rendered interchange");
  if (!item.metadata().empty()) result.report.push_back(item.name() + ": supported Vecto audio metadata is restored; other application metadata is not imported and native identities are assigned");
}
// Declared retime profile: an item keeps its source_range duration on its track.
// LinearTimeWarp maps item-local time t to source_range.start + t * time_scalar;
// FreezeFrame (or a zero scalar) holds source_range.start. One enabled warp per item.
struct TimeWarp final { double scalar{1}; bool freeze{}; };
TimeWarp time_warp(const sdk::Item& item, core::EditorialImport& result) {
  TimeWarp warp; bool found{};
  for (const auto& effect : item.effects()) {
    if (!effect) throw std::runtime_error(item.name() + ": invalid OTIO effect");
    if (!effect->enabled()) { result.report.push_back(item.name() + ": disabled effect '" + effect->effect_name() + "' ignored"); continue; }
    const auto* linear = dynamic_cast<const sdk::LinearTimeWarp*>(effect.value);
    if (!linear) throw std::runtime_error(item.name() + ": effect '" + effect->effect_name() + "' requires rendered interchange");
    if (found) throw std::runtime_error(item.name() + ": stacked time warps require rendered interchange");
    found = true; warp.scalar = linear->time_scalar();
    warp.freeze = dynamic_cast<const sdk::FreezeFrame*>(linear) || warp.scalar == 0;
    if (warp.freeze) continue;
    if (!std::isfinite(warp.scalar)) throw std::runtime_error(item.name() + ": invalid time warp");
    if (warp.scalar < 0) throw std::runtime_error(item.name() + ": reverse time warps require rendered interchange");
    if (warp.scalar < .001 || warp.scalar > 1000)
      throw std::runtime_error(item.name() + ": time warps outside 0.1%-100000% require rendered interchange");
  }
  return warp;
}
bool has_audio(const core::EditorialImport& value) {
  return std::ranges::any_of(value.tracks, [](const core::EditorialTrack& track) {
    return track.intent.audio || std::ranges::any_of(track.compositions,
        [](const core::EditorialComposition& nested) { return nested.source && has_audio(*nested.source); });
  });
}
core::EditorialImport read_composition(const sdk::Composition& container, core::EditorialTime origin,
    const std::filesystem::path& source, std::stop_token stop, std::size_t& count, unsigned depth, bool wrap = false,
    const sdk::Item* warped = nullptr) {
  if (depth > 16) throw std::runtime_error("OTIO compositions exceed 16 levels");
  sdk::ErrorStatus error;
  core::EditorialImport result; result.name = container.name(); result.intent.origin = origin;
  result.intent.duration = time(wrap ? container.duration(&error) : container.available_range(&error).duration()); checked(error);
  result.intent.markers = markers(container); supported_item(container, result, &container == warped);
  if (container.children().size() > 1024) throw std::runtime_error("Too many OTIO tracks");
  std::vector<std::pair<const sdk::Track*, const sdk::Composable*>> layers;
  if (wrap) layers.emplace_back(nullptr, &container);
  else if (const auto* track = dynamic_cast<const sdk::Track*>(&container)) layers.emplace_back(track, nullptr);
  else for (const auto& child : container.children()) {
    const auto* child_track = dynamic_cast<const sdk::Track*>(child.value);
    if (child_track && !child_track->source_range()) layers.emplace_back(child_track, nullptr);
    else layers.emplace_back(nullptr, child.value);
  }
  for (const auto& [track, single] : layers) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    if (track && track->kind() != sdk::Track::Kind::video && track->kind() != sdk::Track::Kind::audio)
      throw std::runtime_error("Only Video and Audio track kinds are supported");
    core::EditorialTrack native; native.name = track ? track->name() : single->name(); native.enabled = !track || track->enabled();
    native.intent.audio = track && track->kind() == sdk::Track::Kind::audio;
    native.intent.duration = time(track ? track->available_range(&error).duration() : single->duration(&error)); checked(error);
    native.intent.origin = {0, result.intent.origin.rate}; if (track) { native.intent.markers = markers(*track); supported_item(*track, result, track == warped); }
    std::vector<const sdk::Composable*> items;
    if (single) items.push_back(single); else for (const auto& item : track->children()) items.push_back(item.value);
    double cursor{};
    for (const auto* item : items) {
      if (++count > 10000 || stop.stop_requested()) throw std::runtime_error("Cancelled or too many OTIO items");
      const auto duration = item->duration(&error); checked(error);
      if (!core::valid_editorial_time(time(duration)) || duration.value() < 0) throw std::runtime_error("Invalid OTIO duration");
      if (const auto* gap = dynamic_cast<const sdk::Gap*>(item)) {
        supported_item(*gap, result);
        if (!gap->markers().empty()) throw std::runtime_error("Gap-attached markers are not yet supported");
        cursor += duration.to_seconds(); continue;
      }
      if (const auto* nested = dynamic_cast<const sdk::Composition*>(item)) {
        const auto range = nested->trimmed_range(&error); checked(error);
        const auto warp = time_warp(*nested, result);
        auto composition = std::make_shared<core::EditorialImport>(read_composition(*nested,
            {0, range.start_time().rate()}, source, stop, count, depth + 1, false, nested));
        core::EditorialComposition placement; placement.name = nested->name(); placement.source = composition; placement.enabled = nested->enabled();
        placement.timing.in_seconds = origin.seconds() + cursor;
        placement.timing.out_seconds = placement.timing.in_seconds + duration.to_seconds();
        placement.timing.source_offset_seconds = range.start_time().to_seconds();
        if (warp.freeze) {
          if (has_audio(*composition)) throw std::runtime_error(nested->name() + ": frozen audio requires rendered interchange");
          placement.timing.playback = core::CompositionPlayback::hold_frame;
          placement.timing.hold_seconds = range.start_time().to_seconds();
          result.report.push_back(nested->name() + ": FreezeFrame becomes an editable Hold Frame composition");
        } else if (warp.scalar != 1) {
          placement.timing.speed = warp.scalar;
          result.report.push_back(nested->name() + ": LinearTimeWarp becomes editable composition Speed" +
              std::string(has_audio(*composition) ? "; nested audio is varispeed (pitch follows speed)" : ""));
        }
        native.compositions.push_back(std::move(placement));
        result.report.insert(result.report.end(), composition->report.begin(), composition->report.end());
        cursor += duration.to_seconds(); continue;
      }
      const auto* clip = dynamic_cast<const sdk::Clip*>(item);
      if (!clip) throw std::runtime_error("Transitions require rendered interchange");
      const auto warp = time_warp(*clip, result); supported_item(*clip, result, true);
      const auto* reference = clip->media_reference();
      if (!reference) throw std::runtime_error(clip->name() + ": absent media reference");
      const auto range = clip->trimmed_range(&error); checked(error);
      // Media the clip needs on its own clock: a freeze keeps a unit-rate window.
      const auto consumed = sdk::RationalTime(range.duration().value() * (warp.freeze ? 1 : warp.scalar), range.duration().rate());
      const auto inferred_start = sdk::RationalTime(std::min(0., range.start_time().value()), range.start_time().rate());
      const auto available = reference->available_range().value_or(sdk::TimeRange(
          inferred_start, range.start_time() + consumed - inferred_start));
      if (!reference->available_range()) result.report.push_back(clip->name() + ": media extent inferred from source range; decoder probe will verify it");
      const auto media_origin = time(available.start_time());
      const auto source_duration = time(available.duration());
      core::ImageIntent image; image.name = clip->name().empty() ? "Clip" : clip->name();
      image.asset = core::make_uuid_v7(); image.digest = std::string(64, '0');
      image.width = result.width; image.height = result.height;
      image.video.emplace(); auto& video = *image.video;
      video.duration_seconds = source_duration.seconds();
      video.frames_per_second = native.intent.audio ? result.intent.origin.rate : range.start_time().rate();
      video.start_seconds = result.intent.origin.seconds() + cursor;
      video.source_in = range.start_time().to_seconds() - media_origin.seconds();
      const auto length = range.duration().to_seconds();
      if (warp.freeze) {
        // Time Remap keeps a unit-rate window as long as the hold; place it in the media around the held frame.
        if (native.intent.audio) throw std::runtime_error(image.name + ": frozen audio requires rendered interchange");
        if (video.source_in >= video.duration_seconds || length > video.duration_seconds)
          throw std::runtime_error(image.name + ": FreezeFrame needs a held frame and hold length inside the available media");
        video.retime.mode = core::VideoRetimeMode::remap; video.retime.source_time = video.source_in;
        video.source_in = std::max(0., std::min(video.source_in, video.duration_seconds - length));
        video.source_out = video.source_in + length;
      } else {
        video.retime.speed = warp.scalar * 100;
        video.source_out = video.source_in + length * warp.scalar;
        if (video.source_out > video.duration_seconds + 1e-9)
          throw std::runtime_error(image.name + ": LinearTimeWarp needs more media than is available");
      }
      if (video.source_out > video.duration_seconds && video.source_out - video.duration_seconds < 1e-9)
        video.source_out = video.duration_seconds;
      video.editorial.emplace(); video.editorial->origin = media_origin; video.editorial->markers = markers(*clip);
      video.editorial->audio = native.intent.audio;
      video.embedded_audio = false; // Embedded movie sound must not duplicate the audio track.
      if (native.intent.audio) {
        video.editorial->muted = !clip->enabled();
        const auto metadata = clip->metadata(); // The const SDK accessor returns a copy.
        const auto own = metadata.find("vecto");
        if (own != metadata.end()) if (const auto* values = std::any_cast<sdk::AnyDictionary>(&own->second)) {
          const auto gain = values->find("audio_gain");
          if (gain != values->end()) {
            const auto version = values->find("editorial_version");
            const auto* number = version == values->end() ? nullptr : std::any_cast<std::int64_t>(&version->second);
            if (!number || *number != 1) throw std::runtime_error(image.name + ": unsupported Vecto audio metadata version");
            if (const auto* value = std::any_cast<double>(&gain->second)) video.editorial->gain = *value;
            else if (const auto* gain_value = std::any_cast<std::int64_t>(&gain->second)) video.editorial->gain = double(*gain_value);
            else throw std::runtime_error(image.name + ": invalid Vecto audio gain metadata");
          }
        }
      }
      if (const auto* sequence = dynamic_cast<const sdk::ImageSequenceReference*>(reference)) {
        video.editorial->sequence = core::ImageSequenceIntent{sequence->name_prefix(), sequence->name_suffix(),
            sequence->start_frame(), sequence->frame_step(), sequence->frame_zero_padding(), sequence->rate()};
        image.locator = locator(sequence->target_url_base(), source);
        if (sequence->missing_frame_policy() != sdk::ImageSequenceReference::MissingFramePolicy::error)
          throw std::runtime_error(image.name + ": non-error missing-frame policies are not yet supported");
      } else if (const auto* external = dynamic_cast<const sdk::ExternalReference*>(reference)) {
        image.locator = locator(external->target_url(), source);
      } else if (dynamic_cast<const sdk::MissingReference*>(reference)) {
        image.locator = "missing-media"; video.editorial->missing_reference = true;
        result.report.push_back(image.name + ": missing-media placeholder; timing retained");
      } else throw std::runtime_error(image.name + ": unsupported media reference");
      if (!clip->enabled() && !native.intent.audio) image.visibility = core::Visibility::off;
      if (!core::valid_image(image)) throw std::runtime_error(image.name + ": invalid or unsupported source range/rate");
      result.report.push_back(image.name + (warp.freeze ? ": editable freeze frame (Time Remap hold), trims and markers" :
          warp.scalar != 1 ? std::string(": editable constant Speed, trims and markers") +
              (native.intent.audio ? "; audio is varispeed (pitch follows speed)" : "") :
          ": editable unit-rate clip, trims and markers"));
      native.clips.push_back(std::move(image)); cursor += duration.to_seconds();
    }
    if (std::abs(cursor - native.intent.duration.seconds()) > 1e-8)
      throw std::runtime_error(native.name + ": inconsistent composition duration");
    result.tracks.push_back(std::move(native));
  }
  return result;
}
}
core::EditorialImport parse_editorial(std::string_view json, const std::filesystem::path& source,
    std::optional<double> fallback_rate, std::stop_token stop) {
  bounded_json(json, stop); sdk::ErrorStatus error;
  Hold<sdk::SerializableObject> object(sdk::SerializableObject::from_json_string(std::string(json), &error)); checked(error);
  const auto* timeline = dynamic_cast<sdk::Timeline*>(object.value);
  if (!timeline || !timeline->tracks()) throw std::runtime_error("Import requires an OTIO Timeline");
  core::EditorialTime origin;
  if (timeline->global_start_time()) origin = time(*timeline->global_start_time());
  else {
    if (!fallback_rate || !std::isfinite(*fallback_rate) || *fallback_rate < 1 || *fallback_rate > 240)
      throw std::runtime_error("OTIO has no sequence rate; select an explicit import rate");
    origin = {0, *fallback_rate};
  }
  std::size_t count{};
  auto result = read_composition(*timeline->tracks(), origin, source, stop, count, 0,
      bool(timeline->tracks()->source_range()) || !timeline->tracks()->enabled());
  result.name = timeline->name();
  result.report.push_back("Nested tracks and stacks use editable Artboard Instances with source-rate timing");
  return result;
}
} // namespace vecto::otio
