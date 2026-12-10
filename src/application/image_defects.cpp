#include "vecto/core/image_defects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/video_intent.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::core {
namespace {
bool repaired_by_cleanup(const DrawItem& item) {
  return std::ranges::any_of(item.style_program.view(), [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& effect) {
      return effect.enabled && effect.type == EffectType::nan_cleanup;
    });
  });
}

// The source frame number an image item shows: a sequence's file number, 0 for a still.
std::optional<std::int64_t> shown_frame(const DrawItem& item) {
  if (item.image_pixels) {
    return item.image_pixels->source_frame ? item.image_pixels->source_frame->pts : 0;
  }
  if (item.image_plate) return item.image_plate->frame.pts;
  return std::nullopt;
}
} // namespace

bool ImageDefectLog::record(const EvaluatedScene& scene) {
  bool changed = false;
  std::vector<Uuid> shown;
  for (const auto& item : scene.items) {
    const auto frame = shown_frame(item);
    if (!frame || std::ranges::find(shown, item.owner) != shown.end()) continue;
    shown.push_back(item.owner);
    auto found = std::ranges::find(entries_, item.owner, &std::pair<Uuid, Entry>::first);
    // A cached frame keeps no pixels: what its decode found was recorded when it was shown.
    const auto defects = item.image_pixels ? std::optional{item.image_pixels->nonfinite_pixels} : std::nullopt;
    if (found == entries_.end()) {
      if (!defects || *defects == 0) continue;
      entries_.emplace_back(item.owner, Entry{});
      found = std::prev(entries_.end());
    }
    auto& entry = found->second;
    if (defects) {
      auto& stored = entry.frames[*frame];
      if (stored != *defects) changed = true;
      stored = *defects;
      if (!*defects) entry.frames.erase(*frame);
    }
    const auto known = entry.frames.find(*frame);
    const auto current = known == entry.frames.end() ? 0 : known->second;
    const bool repaired = repaired_by_cleanup(item);
    changed = changed || current != entry.current || repaired != entry.repaired;
    entry.current = current;
    entry.repaired = repaired;
  }
  for (auto& [owner, entry] : entries_) {
    if (entry.current == 0 || std::ranges::find(shown, owner) != shown.end()) continue;
    entry.current = 0;
    changed = true;
  }
  if (changed) ++revision_;
  return changed;
}

void ImageDefectLog::clear() noexcept {
  if (entries_.empty()) return;
  entries_.clear();
  ++revision_;
}

std::vector<ImageDefects> image_defects(const Document& document, const ImageDefectLog& log) {
  std::vector<ImageDefects> result;
  const auto add = [&](const Uuid& owner) -> ImageDefects& {
    const auto found = std::ranges::find(result, owner, &ImageDefects::owner);
    if (found != result.end()) return *found;
    ImageDefects created;
    created.owner = owner;
    return result.emplace_back(std::move(created));
  };
  for (const auto& [owner, entry] : log.entries_) {
    if (!document.raster.find_image(owner) || entry.frames.empty()) continue;
    auto& defects = add(owner);
    defects.current = entry.current;
    defects.repaired = entry.repaired;
    defects.frames.assign(entry.frames.begin(), entry.frames.end());
  }
  // A sequence also knows the frames scanned or decoded for the playback cache.
  for (const auto& image : document.raster.images()) {
    const auto report = image.video_source ? image.video_source->sequence_report() : std::nullopt;
    if (!report || report->defective.empty()) continue;
    auto& defects = add(image.id);
    defects.unchecked = report->unchecked.size();
    for (const auto& frame : report->defective) {
      const auto known = std::ranges::find(defects.frames, frame.first, &std::pair<std::int64_t, std::uint64_t>::first);
      if (known == defects.frames.end()) defects.frames.push_back(frame);
    }
    std::ranges::sort(defects.frames);
  }
  return result;
}

std::size_t scan_image_defects(const ImageIntent& image, std::stop_token stop,
    const std::function<void(std::size_t, std::size_t)>& progress) {
  const auto source = image.video_source;
  const auto report = source ? source->sequence_report() : std::nullopt;
  if (!report || report->unchecked.empty() || !image.video || !image.video->editorial ||
      !image.video->editorial->sequence) {
    return 0;
  }
  const auto& sequence = *image.video->editorial->sequence;
  auto reader = source->make_analysis_reader(stop);
  if (!reader) throw std::runtime_error("The image sequence cannot be read for scanning");
  const auto total = report->unchecked.size();
  std::size_t done = 0;
  for (const auto number : report->unchecked) {
    if (stop.stop_requested()) break;
    // The middle of the frame's time span, so rounding never picks its neighbour.
    const double frames = double(number - sequence.start_frame) + .5 * double(sequence.frame_step);
    (void)reader->frame(frames / sequence.rate);
    ++done;
    if (progress) progress(done, total);
  }
  return done;
}

std::optional<ImageDefects> image_defects(const Document& document, const ImageDefectLog& log, const Uuid& owner) {
  for (auto& defects : image_defects(document, log)) {
    if (defects.owner == owner) return std::move(defects);
  }
  const auto* image = document.raster.find_image(owner);
  const auto report = image && image->video_source ? image->video_source->sequence_report() : std::nullopt;
  if (!report) return std::nullopt;
  // A sequence without defects so far still reports the frames left to scan.
  ImageDefects pending;
  pending.owner = owner;
  pending.unchecked = report->unchecked.size();
  return pending;
}
} // namespace vecto::core
