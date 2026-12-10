#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/group_intent.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

bool valid_drawing_sheet(const DrawingSheetIntent& sheet) noexcept {
  if (sheet.exposures.size() > kMaximumDrawingExposures) return false;
  std::int64_t previous_end = std::int64_t(-kDrawingFrameLimit) - 1;
  for (const auto& exposure : sheet.exposures) {
    if (exposure.start >= exposure.end || exposure.start < -kDrawingFrameLimit || exposure.end > kDrawingFrameLimit ||
        exposure.start < previous_end || (!exposure.drawing.text().empty() && !is_uuid_v7(exposure.drawing.text())) ||
        (exposure.tween && (exposure.drawing.text().empty() || !valid_drawing_tween(*exposure.tween))))
      return false;
    previous_end = exposure.end;
  }
  for (std::size_t i = 0; i < sheet.roles.size(); ++i) {
    const auto& entry = sheet.roles[i];
    if (entry.role == DrawingRole::none || std::uint8_t(entry.role) >= kDrawingRoleCount ||
        !is_uuid_v7(entry.drawing.text()) || (i && !(sheet.roles[i - 1].drawing.text() < entry.drawing.text())))
      return false;
  }
  if (const auto& chart = sheet.mouth_chart) {
    if (chart->phonemes.size() > kMaximumMouthPhonemes ||
        (!chart->dialogue.text().empty() && !is_uuid_v7(chart->dialogue.text())))
      return false;
    for (std::size_t i = 0; i < chart->phonemes.size(); ++i) {
      const auto& phoneme = chart->phonemes[i];
      if (!valid_mouth_label(phoneme.label) || (!phoneme.drawing.text().empty() && !is_uuid_v7(phoneme.drawing.text())) ||
          std::ranges::any_of(chart->phonemes.begin(), chart->phonemes.begin() + std::ptrdiff_t(i),
                              [&](const MouthPhoneme& other) { return other.label == phoneme.label; }))
        return false;
    }
  }
  if (sheet.scan_cleanup && !valid_scan_cleanup(*sheet.scan_cleanup)) return false;
  if (sheet.library_links.size() > kMaximumDrawingExposures ||
      !std::ranges::all_of(sheet.library_links, [](const DrawingLibraryLink& link) {
        return !link.asset.empty() && link.asset.size() <= kMaximumAssetId && is_uuid_v7(link.source.text()) &&
               is_uuid_v7(link.drawing.text());
      }))
    return false;
  if (sheet.takes.size() > kMaximumDrawingTakes || (!sheet.takes.empty() && (sheet.takes.size() < 2 ||
      sheet.active_take >= sheet.takes.size() || !sheet.takes[sheet.active_take].exposures.empty())) ||
      (sheet.takes.empty() && sheet.active_take))
    return false;
  for (std::size_t i = 0; i < sheet.takes.size(); ++i) {
    const auto& take = sheet.takes[i];
    DrawingSheetIntent timing;
    timing.exposures = take.exposures;
    if (take.name.empty() || take.name.size() > kMaximumTakeName || !valid_drawing_sheet(timing) ||
        std::ranges::any_of(sheet.takes.begin(), sheet.takes.begin() + std::ptrdiff_t(i),
                            [&](const DrawingTake& other) { return other.name == take.name; }))
      return false;
  }
  if (sheet.scan_registration && !valid_scan_registration(*sheet.scan_registration)) return false;
  return true;
}

bool scanned_drawing_layer(const Document& document, const Uuid& id) noexcept {
  const auto* group = document.find_group(id);
  return group && group->drawing_sheet && group->drawing_sheet->scan_cleanup;
}

bool valid_scan_cleanup(const ScanCleanup& cleanup) noexcept {
  return std::isfinite(cleanup.paper) && std::isfinite(cleanup.ink) && cleanup.paper >= 0 && cleanup.paper <= 1 &&
         cleanup.ink >= 0 && cleanup.ink <= 1;
}

bool valid_scan_registration(const ScanRegistration& registration) noexcept {
  return is_uuid_v7(registration.reference.text()) && std::isfinite(registration.a.x) &&
         std::isfinite(registration.a.y) && std::isfinite(registration.b.x) && std::isfinite(registration.b.y) &&
         std::isfinite(registration.radius) && registration.radius >= 1 && registration.radius <= kScanSearchRadiusMaximum;
}

std::pair<std::int32_t, std::int32_t> drawing_assignment_range(const DrawingSheetIntent& sheet, std::int32_t frame,
                                                               std::int32_t length) noexcept {
  if (const auto index = drawing_exposure_at(sheet, frame)) return {frame, sheet.exposures[*index].end};
  if (frame < -kDrawingFrameLimit || frame >= kDrawingFrameLimit) return {frame, frame};
  const auto next = std::ranges::upper_bound(sheet.exposures, frame, {}, &DrawingExposure::start);
  auto end = std::int64_t(frame) + std::max(1, length);
  if (next != sheet.exposures.end()) end = std::min<std::int64_t>(end, next->start);
  return {frame, end <= kDrawingFrameLimit ? std::int32_t(end) : frame};
}

std::optional<std::size_t> drawing_hold_seam(const DrawingSheetIntent& sheet, std::int32_t frame) noexcept {
  const auto index = drawing_exposure_at(sheet, frame);
  if (!index || *index == 0) return std::nullopt;
  const auto& before = sheet.exposures[*index - 1];
  const auto& after = sheet.exposures[*index];
  return after.start == frame && before.end == frame && before.drawing == after.drawing ? index : std::nullopt;
}

void join_drawing_holds(DrawingSheetIntent& sheet, std::int32_t frame) {
  const auto found = drawing_exposure_at(sheet, frame);
  if (!found) return;
  auto& exposures = sheet.exposures;
  auto index = *found;
  if (index + 1 < exposures.size() && exposures[index + 1].start == exposures[index].end &&
      exposures[index + 1].drawing == exposures[index].drawing) {
    // The joined hold keeps the later part's tween, else its own.
    exposures[index].end = exposures[index + 1].end;
    if (exposures[index + 1].tween) exposures[index].tween = exposures[index + 1].tween;
    exposures.erase(exposures.begin() + std::ptrdiff_t(index + 1));
  }
  if (index > 0 && exposures[index - 1].end == exposures[index].start &&
      exposures[index - 1].drawing == exposures[index].drawing) {
    exposures[index - 1].end = exposures[index].end;
    if (exposures[index].tween) exposures[index - 1].tween = exposures[index].tween;
    exposures.erase(exposures.begin() + std::ptrdiff_t(index));
  }
}

MouthChart preston_blair_mouth_chart() {
  MouthChart chart;
  for (const char* label : {"AI", "E", "O", "U", "CDGKNRSThYZ", "FV", "L", "MBP", "WQ", "rest"})
    chart.phonemes.push_back({label, {}});
  return chart;
}

std::string mouth_labels(const MouthChart& chart, const Uuid& drawing) {
  std::string labels;
  if (drawing.text().empty()) return labels;
  for (const auto& phoneme : chart.phonemes)
    if (phoneme.drawing == drawing) labels += (labels.empty() ? "" : "/") + phoneme.label;
  return labels;
}

bool is_dialogue_source(const Document& document, const Uuid& id) noexcept {
  const auto* image = document.raster.find_image(id);
  return (image && is_editorial_audio(*image)) || document.find_sound(id);
}

bool valid_mouth_label(std::string_view label) noexcept {
  return !label.empty() && label.size() <= kMaximumMouthLabel &&
      std::ranges::none_of(label, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

std::optional<std::size_t> drawing_exposure_at(const DrawingSheetIntent& sheet, double frame) noexcept {
  if (!std::isfinite(frame)) return std::nullopt;
  const double floored = std::floor(frame);
  if (floored < -kDrawingFrameLimit || floored >= kDrawingFrameLimit) return std::nullopt;
  const auto f = std::int32_t(floored);
  const auto it = std::ranges::upper_bound(sheet.exposures, f, {}, &DrawingExposure::start);
  if (it == sheet.exposures.begin()) return std::nullopt;
  const auto index = std::size_t(std::prev(it) - sheet.exposures.begin());
  return f < sheet.exposures[index].end ? std::optional{index} : std::nullopt;
}

Uuid exposed_drawing(const DrawingSheetIntent& sheet, double frame) noexcept {
  const auto index = drawing_exposure_at(sheet, frame);
  return index ? sheet.exposures[*index].drawing : Uuid{};
}

Uuid shown_drawing(const DrawingSheetIntent& sheet, double frame) noexcept {
  if (!sheet.show.empty()) return sheet.show;
  // A tween in-between, in a gap too, starts from key cel A.
  if (const auto tween = drawing_tween_at(sheet, frame)) return tween->from;
  return exposed_drawing(sheet, frame);
}

void remove_drawing_exposure(DrawingSheetIntent& sheet, std::int32_t start, std::int32_t end) {
  if (start >= end) return;
  std::vector<DrawingExposure> kept;
  kept.reserve(sheet.exposures.size() + 1);
  for (const auto& exposure : sheet.exposures) {
    if (exposure.end <= start || exposure.start >= end) { kept.push_back(exposure); continue; }
    if (exposure.start < start) kept.push_back({exposure.start, start, exposure.drawing});
    if (exposure.end > end) kept.push_back({end, exposure.end, exposure.drawing, exposure.tween});
  }
  sheet.exposures = std::move(kept);
}

bool assign_drawing_exposure(DrawingSheetIntent& sheet, std::int32_t start, std::int32_t end, const Uuid& drawing) {
  return assign_drawing_exposure(sheet, DrawingExposure{start, end, drawing});
}

bool assign_drawing_exposure(DrawingSheetIntent& sheet, const DrawingExposure& exposure) {
  const auto start = exposure.start, end = exposure.end;
  if (start >= end || start < -kDrawingFrameLimit || end > kDrawingFrameLimit) return false;
  auto candidate = sheet;
  remove_drawing_exposure(candidate, start, end);
  const auto at = std::ranges::upper_bound(candidate.exposures, start, {}, &DrawingExposure::start);
  candidate.exposures.insert(at, exposure);
  if (!valid_drawing_sheet(candidate)) return false;
  sheet = std::move(candidate);
  return true;
}

DrawingRole drawing_role(const DrawingSheetIntent& sheet, const Uuid& drawing) noexcept {
  const auto it = std::ranges::lower_bound(sheet.roles, drawing.text(), {},
      [](const DrawingRoleEntry& entry) -> const std::string& { return entry.drawing.text(); });
  return it != sheet.roles.end() && it->drawing == drawing ? it->role : DrawingRole::none;
}

void set_drawing_role(DrawingSheetIntent& sheet, const Uuid& drawing, DrawingRole role) {
  const auto it = std::ranges::lower_bound(sheet.roles, drawing.text(), {},
      [](const DrawingRoleEntry& entry) -> const std::string& { return entry.drawing.text(); });
  const bool found = it != sheet.roles.end() && it->drawing == drawing;
  if (role == DrawingRole::none) { if (found) sheet.roles.erase(it); return; }
  if (found) it->role = role;
  else sheet.roles.insert(it, {drawing, role});
}

bool drawing_role_accepted(const DrawingSheetIntent& sheet, const Uuid& drawing, DrawingRoleMask mask) noexcept {
  return mask == 0 || (mask & drawing_role_bit(drawing_role(sheet, drawing))) != 0;
}

std::vector<std::pair<Uuid, std::int32_t>> onion_drawings(const DrawingSheetIntent& sheet, double frame,
                                                           const OnionQuery& query) {
  std::vector<std::pair<Uuid, std::int32_t>> result;
  if (!std::isfinite(frame)) return result;
  const auto current = exposed_drawing(sheet, frame);
  const auto f = std::floor(frame);
  const auto accept = [&](const Uuid& drawing) {
    return !drawing.text().empty() && drawing != current && drawing_role_accepted(sheet, drawing, query.roles) &&
           std::ranges::none_of(result, [&](const auto& entry) { return entry.first == drawing; });
  };
  if (query.mode == OnionMode::frames) {
    // What is exposed every `step` frames; a held or filtered slot stays empty.
    const auto step = std::max(1, query.step);
    for (const std::int32_t sign : {-1, 1})
      for (std::int32_t k = 1; k <= (sign < 0 ? query.before : query.after); ++k)
        if (const auto drawing = exposed_drawing(sheet, f + double(sign) * k * step); accept(drawing))
          result.emplace_back(drawing, sign * k);
    return result;
  }
  // First exposure starting after the frame; everything before it is "previous".
  const auto split = std::size_t(std::ranges::upper_bound(sheet.exposures, f, {},
      [](const DrawingExposure& e) { return double(e.start); }) - sheet.exposures.begin());
  const auto collect = [&](auto first, auto last, std::int32_t limit, std::int32_t sign) {
    std::int32_t found{};
    for (auto it = first; it != last && found < limit; ++it)
      if (accept(it->drawing)) result.emplace_back(it->drawing, sign * ++found);
  };
  collect(sheet.exposures.rbegin() + std::ptrdiff_t(sheet.exposures.size() - split), sheet.exposures.rend(), query.before, -1);
  collect(sheet.exposures.begin() + std::ptrdiff_t(split), sheet.exposures.end(), query.after, 1);
  return result;
}

std::vector<std::int32_t> drawing_change_frames(const DrawingSheetIntent& sheet) {
  std::vector<std::int32_t> frames;
  std::optional<std::int32_t> previous_end;
  Uuid previous;
  for (const auto& exposure : sheet.exposures) {
    const bool contiguous = previous_end && *previous_end == exposure.start;
    if (!contiguous && previous_end && !previous.text().empty()) frames.push_back(*previous_end);  // to gap
    if (!contiguous || exposure.drawing != previous) frames.push_back(exposure.start);
    previous_end = exposure.end;
    previous = exposure.drawing;
  }
  if (previous_end && !previous.text().empty()) frames.push_back(*previous_end);
  return frames;
}

}  // namespace vecto::core
