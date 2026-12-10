#include "vecto/core/drawing_sheet.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
bool in_range(std::int64_t start, std::int64_t end) {
  return start < end && start >= -kDrawingFrameLimit && end <= kDrawingFrameLimit;
}
}  // namespace

bool place_drawing_exposures(DrawingSheetIntent& sheet, const std::vector<DrawingExposure>& sources,
                             std::int64_t offset, bool mirror, std::vector<std::int32_t>* placed) {
  auto candidate = sheet;
  std::vector<std::int32_t> starts;
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const auto& source = sources[i];
    const auto start = mirror ? offset - source.end : offset + source.start;
    const auto end = mirror ? offset - source.start : offset + source.end;
    DrawingExposure placed_exposure{std::int32_t(start), std::int32_t(end), source.drawing, source.tween};
    if (mirror) {
      // Reversed, a tween A -> B runs B -> A: it moves to B's copy with its eases swapped.
      placed_exposure.tween.reset();
      if (i > 0 && sources[i - 1].end == source.start && sources[i - 1].tween) {
        placed_exposure.tween = sources[i - 1].tween;
        std::swap(placed_exposure.tween->ease_out, placed_exposure.tween->ease_in);
      }
    }
    if (!in_range(start, end) || !assign_drawing_exposure(candidate, placed_exposure)) return false;
    starts.push_back(std::int32_t(start));
  }
  sheet = std::move(candidate);
  if (placed) *placed = std::move(starts);
  return true;
}

bool insert_drawing_time(DrawingSheetIntent& sheet, std::int32_t frame, std::int32_t count) {
  if (count < 0 || count > kDrawingFrameLimit) return false;
  if (count == 0 || sheet.exposures.empty() || sheet.exposures.back().end <= frame) return true;
  if (std::int64_t(sheet.exposures.back().end) + count > kDrawingFrameLimit) return false;
  for (auto& exposure : sheet.exposures) {
    if (exposure.start >= frame) exposure.start += count;
    if (exposure.end > frame) exposure.end += count;
  }
  return true;
}

void remove_drawing_time(DrawingSheetIntent& sheet, std::int32_t start, std::int32_t end) {
  if (start >= end) return;
  // Frames inside the removed range collapse onto its start.
  const auto map = [&](std::int32_t frame) { return frame >= end ? frame - (end - start) : std::min(frame, start); };
  std::vector<DrawingExposure> kept;
  kept.reserve(sheet.exposures.size());
  for (const auto& exposure : sheet.exposures)
    if (const auto first = map(exposure.start), last = map(exposure.end); first < last)
      kept.push_back({first, last, exposure.drawing, exposure.tween});
  sheet.exposures = std::move(kept);
}

bool retime_drawing_exposures(DrawingSheetIntent& sheet, const std::vector<std::int32_t>& starts,
                              const std::vector<std::int32_t>& lengths, std::vector<std::int32_t>* resulting) {
  if (starts.size() != lengths.size()) return false;
  auto candidate = sheet;
  std::vector<std::int32_t> mapped(starts.size());
  std::size_t found{};
  std::int64_t shift{};
  for (auto& exposure : candidate.exposures) {
    const auto start = std::int64_t(exposure.start) + shift;
    auto end = std::int64_t(exposure.end) + shift;
    if (const auto at = std::ranges::find(starts, exposure.start); at != starts.end()) {
      const auto index = std::size_t(at - starts.begin());
      if (lengths[index] < 1) return false;
      end = start + lengths[index];
      shift += lengths[index] - (exposure.end - exposure.start);
      mapped[index] = std::int32_t(start);
      ++found;
    }
    if (!in_range(start, end)) return false;
    exposure.start = std::int32_t(start);
    exposure.end = std::int32_t(end);
  }
  if (found != starts.size()) return false;
  sheet = std::move(candidate);
  if (resulting) *resulting = std::move(mapped);
  return true;
}

void replace_drawing_references(DrawingSheetIntent& sheet, const Uuid& from, const Uuid& to) {
  const auto swap = [&](Uuid& id) { if (id == from) id = to; };
  for (auto& exposure : sheet.exposures) swap(exposure.drawing);
  for (auto& take : sheet.takes)
    for (auto& exposure : take.exposures) swap(exposure.drawing);
  swap(sheet.show);
  for (auto& entry : sheet.roles) swap(entry.drawing);
  std::ranges::sort(sheet.roles, {}, [](const DrawingRoleEntry& entry) -> const std::string& { return entry.drawing.text(); });
  if (sheet.mouth_chart)
    for (auto& phoneme : sheet.mouth_chart->phonemes) swap(phoneme.drawing);
  for (auto& link : sheet.library_links) swap(link.drawing);
}

}  // namespace vecto::core
