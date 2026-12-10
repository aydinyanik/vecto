#include "vecto/core/video_time_map.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/artboard_composition.hpp"
#include "editorial_common.hpp"
#include <algorithm>

namespace vecto::otio {
using namespace detail;
namespace {
std::string media_url(const std::string& locator) {
  if (locator.find("://") != std::string::npos) return locator;
  std::string result = locator.starts_with('/') ? "file://" :
      locator.size()>2 && locator[1]==':' ? "file:///" : "";
  constexpr char hex[]="0123456789ABCDEF";
  for (const unsigned char c:locator) {
    if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') ||
        c=='/' || c==':' || c=='-' || c=='_' || c=='.' || c=='~') result+=static_cast<char>(c);
    else if(c=='\\') result+='/';
    else { result+='%'; result+=hex[c>>4]; result+=hex[c&15]; }
  }
  return result;
}
void collect(const core::Document& doc, const std::vector<core::Uuid>& ids,
    std::vector<const core::VectoObjectIntent*>& clips, std::vector<std::string>& report) {
  for (const auto& id : ids) {
    if (const auto* image = doc.raster.find_image(id); image && image->video) clips.push_back(image);
    else if (const auto* group = doc.find_group(id)) {
      if (group->composition) clips.push_back(group); else collect(doc, group->children, clips, report);
    }
    else if (const auto* object = doc.object_of(id)) report.push_back(object->name + ": native artwork omitted from editable OTIO; render to preserve appearance");
  }
}
bool keyed(const core::Document& document, const core::Uuid& id, std::initializer_list<std::string_view> properties) {
  return std::ranges::any_of(properties, [&](std::string_view property) {
    const auto* track = document.find_raw_only_animation_track(id, property);
    return track && track->enabled && !track->keys.empty();
  });
}
bool contains_audio(const core::Document& document, const std::vector<core::Uuid>& ids, unsigned depth) {
  if (depth > 16) throw std::runtime_error("OTIO composition nesting exceeds 16 levels");
  return std::ranges::any_of(ids, [&](const core::Uuid& id) {
    if (const auto* image = document.raster.find_image(id)) return core::is_editorial_audio(*image);
    const auto* group = document.find_group(id);
    if (!group) return false;
    if (group->editorial && group->editorial->audio) return true;
    if (!group->composition) return contains_audio(document, group->children, depth + 1);
    const auto* source = document.find_artboard(group->composition->source);
    return source && contains_audio(document, source->children, depth + 1);
  });
}
void append(sdk::Composition& target, sdk::Composable* item) {
  sdk::ErrorStatus error; if (!target.append_child(item, &error)) { checked(error); throw std::runtime_error("Cannot assemble OTIO track"); }
}
core::EditorialContainer board_timing(const core::ArtboardIntent& board) {
  core::EditorialContainer value;
  if (board.editorial) value = *board.editorial;
  else {
    value.origin = {double(board.timeline.playback_start), board.timeline.fps};
    value.duration = {double(board.timeline.playback_end - board.timeline.playback_start + 1), board.timeline.fps};
  }
  value.markers = board.markers;
  core::shift_editorial_markers(value.markers, -value.origin.seconds());
  return value;
}
Hold<sdk::Stack> export_composition(const core::Document& document, const core::Uuid& id, EditorialExport& result, unsigned depth) {
  if (depth > 16) throw std::runtime_error("OTIO composition nesting exceeds 16 levels");
  const auto* board = document.find_artboard(id);
  if (!board) throw std::runtime_error("Source artboard is missing");
  const auto timing = board_timing(*board);
  Hold<sdk::Stack> stack(new sdk::Stack(board->name)); stack->metadata() = metadata(id);
  markers(*stack, timing.markers);
  const auto rate = timing.origin.rate;
  for (auto child = board->children.rbegin(); child != board->children.rend(); ++child) {
    const auto* group = document.find_group(*child);
    const auto* object = document.object_of(*child); if (!object) continue;
    const bool editorial = group && group->editorial;
    const bool audio_track = editorial ? group->editorial->audio : document.raster.find_image(*child) && core::is_editorial_audio(*document.raster.find_image(*child));
    Hold<sdk::Track> track(new sdk::Track(object->name)); track->metadata() = metadata(object->id);
    track->set_kind(audio_track ? sdk::Track::Kind::audio : sdk::Track::Kind::video);
    track->set_enabled(object->visibility != core::Visibility::off && object->enabled);
    if (editorial) markers(*track, group->editorial->markers);
    std::vector<const core::VectoObjectIntent*> clips;
    collect(document, editorial ? group->children : std::vector<core::Uuid>{*child}, clips, result.report);
    const auto start_time = [&](const auto* node) { if(const auto* image=document.raster.find_image(node->id))return image->video->start_seconds;return document.find_group(node->id)->composition->in_seconds; };
    std::ranges::stable_sort(clips, {}, start_time);
    double cursor{};
    const auto gap = [&](double duration) {
      Hold<sdk::Gap> item(new sdk::Gap(sdk::TimeRange(seconds(0, rate), seconds(duration, rate)))); append(*track, item);
    };
    for (const auto* node : clips) {
      const auto start = start_time(node) - timing.origin.seconds();
      if (start < cursor - 1e-9) throw std::runtime_error(node->name + ": overlapping clips or clip before sequence origin; move it to another track");
      if (start > cursor + 1e-9) gap(start - cursor);
      if (const auto* placement = document.find_group(node->id); placement && placement->composition) {
        const auto& c = *placement->composition;
        const bool freeze = c.playback == core::CompositionPlayback::hold_frame;
        if (c.playback == core::CompositionPlayback::loop || c.playback == core::CompositionPlayback::hold_ends ||
            keyed(document, node->id, {"composition.playback", freeze ? "composition.hold" : "composition.speed"}))
          throw std::runtime_error(node->name + ": animated speed or hold, loop and hold ends require rendered OTIO interchange");
        if (c.out_seconds <= c.in_seconds) continue;
        auto nested = export_composition(document, c.source, result, depth + 1);
        const auto& source_board = *document.find_artboard(c.source);
        const auto source_timing = board_timing(source_board);
        if (freeze && contains_audio(document, source_board.children, depth + 1))
          throw std::runtime_error(node->name + ": frozen audio requires rendered OTIO interchange");
        // Hold Frame exports the clamped/quantized source time the evaluator shows.
        const auto first = freeze ? core::composition_source_seconds(c, c.in_seconds, source_board.timeline.playback_start,
            source_board.timeline.playback_end, source_board.timeline.fps, 0) : std::optional{c.source_offset_seconds};
        if (!first) throw std::runtime_error(node->name + ": held frame lies outside its source artboard");
        nested->set_source_range(sdk::TimeRange(seconds(*first - source_timing.origin.seconds(), source_timing.origin.rate),
            seconds(c.out_seconds - c.in_seconds, source_timing.origin.rate)));
        if (freeze) nested->effects().emplace_back(new sdk::FreezeFrame("Hold Frame"));
        else if (c.speed != 1) nested->effects().emplace_back(new sdk::LinearTimeWarp("Speed", "LinearTimeWarp", c.speed));
        nested->set_enabled(node->enabled && node->visibility != core::Visibility::off);
        nested->set_name(node->name); append(*track, nested);
        cursor = start + c.out_seconds - c.in_seconds;
        result.report.push_back(node->name + ": editable nested composition; linked artboards become separate OTIO compositions. Animated timing, transforms, background and appearance require rendered output");
        continue;
      }
      const auto* image = document.raster.find_image(node->id); const auto& video = *image->video;
      const auto media = video.editorial.value_or(core::EditorialMedia{});
      if (media.audio != audio_track)
        throw std::runtime_error(image->name + ": clip kind differs from its editorial track");
      // Static Speed and an unkeyed Time Remap hold map to the declared LinearTimeWarp/FreezeFrame profile.
      const bool freeze = video.retime.mode == core::VideoRetimeMode::remap;
      if (keyed(document, image->id, {"retime.mode", freeze ? "retime.source_time" : "retime.speed"}))
        throw std::runtime_error(image->name + ": animated speed and time remap require rendered OTIO interchange");
      if (freeze && media.audio) throw std::runtime_error(image->name + ": frozen audio requires rendered OTIO interchange");
      const auto first = core::video_source_time(document, *image, video.start_seconds);
      if (!first) throw std::runtime_error(image->name + ": empty clip source range");
      const auto source_rate = video.editorial ? media.origin.rate : video.frames_per_second;
      const sdk::TimeRange available(time(media.origin), seconds(video.duration_seconds, source_rate));
      const sdk::TimeRange trim(seconds(media.origin.seconds() + *first, source_rate),
          seconds((core::video_source_out(video) - video.source_in) * (freeze ? 1 : 100 / video.retime.speed), source_rate));
      Hold<sdk::MediaReference> reference;
      if (media.missing_reference) reference = new sdk::MissingReference(image->name, available);
      else if (media.sequence) {
        const auto& s = *media.sequence;
        auto directory = media_url(image->locator); if (!directory.ends_with('/')) directory += '/';
        reference = new sdk::ImageSequenceReference(directory, s.prefix, s.suffix, s.start_frame, s.frame_step,
            s.rate, s.padding, sdk::ImageSequenceReference::MissingFramePolicy::error, available);
      } else reference = new sdk::ExternalReference(media_url(image->locator), available);
      Hold<sdk::Clip> clip(new sdk::Clip(image->name, reference, trim, metadata(image->id)));
      clip->set_enabled(image->enabled && image->visibility != core::Visibility::off && (!media.audio || !media.muted));
      if (freeze) clip->effects().emplace_back(new sdk::FreezeFrame("Hold Frame"));
      else if (video.retime.speed != 100) clip->effects().emplace_back(new sdk::LinearTimeWarp("Speed", "LinearTimeWarp", video.retime.speed / 100));
      if (core::video_retimed(document, *image))
        result.report.push_back(image->name + (media.audio ? ": constant speed exported as LinearTimeWarp; audio is varispeed (pitch follows speed)" :
            ": constant speed or hold exported as a standard time warp; Vecto frame interpolation and motion blur require rendered output"));
      if (media.audio) {
        std::any_cast<sdk::AnyDictionary&>(clip->metadata().at("vecto"))["audio_gain"] = media.gain;
        result.report.push_back(image->name + ": static mute uses clip enabled; gain is Vecto metadata. Gain/mute animation and receiver-independent gain require rendered audio");
      }
      markers(*clip, media.markers); append(*track, clip);
      result.report.push_back(image->name + ": media, placement, trims and markers exported; Vecto transforms, animation and appearance require rendered output");
      cursor = start + trim.duration().to_seconds();
    }
    const auto duration = editorial ? group->editorial->duration.seconds() : timing.duration.seconds();
    if (duration > cursor + 1e-9) gap(duration - cursor);
    append(*stack, track);
  }
  return stack;
}
}
EditorialExport serialize_editorial(const core::Document& document, const core::Uuid& id) {
  const auto* board = document.find_artboard(id); if (!board) throw std::runtime_error("Select an artboard");
  EditorialExport result;
  Hold<sdk::Timeline> timeline(new sdk::Timeline(board->name, time(board_timing(*board).origin), metadata(id)));
  auto stack = export_composition(document, id, result, 0); timeline->set_tracks(stack);
  sdk::ErrorStatus error; result.json = timeline->to_json_string(&error); checked(error);
  if (result.json.empty()) throw std::runtime_error("OTIO serialization produced no timeline");
  return result;
}
} // namespace vecto::otio
