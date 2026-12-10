// Drawing Layer exposures in animation clips: scene-frame composition, the drawing editors' funnel,
// Flatten and the sampled-snapshot hook. docs/plans/animation-layers-and-clips.md section 5 owns
// the semantics.
#include "vecto/core/animation_clip_sheets.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

constexpr std::int32_t kFar = kDrawingFrameLimit;

std::int32_t clamped_frame(double frame) noexcept {
  if (!(frame > -kFar)) return -kFar;
  if (!(frame < kFar)) return kFar;
  return static_cast<std::int32_t>(frame);
}

// The first whole frame at or after a mapped boundary, with a little slack for roundoff, so a scene
// frame shows the drawing at its exact source time, as tracks are sampled.
std::int32_t sampled_frame(double frame) noexcept { return clamped_frame(std::ceil(frame - 1e-9)); }

std::int32_t first_whole_frame(double frame) noexcept { return clamped_frame(std::ceil(frame)); }

double clip_rate(const AnimationClip& clip) noexcept {
  return clip.cycle_length > 0.0 ? (clip.cycle_end - clip.cycle_start) / clip.cycle_length : 0.0;
}

std::string object_name(const Document& document, const Uuid& id) {
  if (const auto* node = document.object_of(id); node && !node->name.empty()) return node->name;
  return "a Drawing Layer";
}

// Which side shows its exposures at a frame. Step values switch to the side with at least half
// the weight; `involved` is true wherever a clip contributes at all.
struct Decision final {
  const AnimationClip* winner{};
  bool involved{};
  friend bool operator==(const Decision&, const Decision&) = default;
};

Decision decide(const Document& document, const Uuid& layer, double frame) {
  const auto mix = animation_clip_mix(document, std::nullopt, layer, kAnimationClipDrawingExposures, frame);
  Decision decision;
  if (mix.empty()) return decision;
  const bool first = mix.first && mix.first_weight > 0.0;
  const bool second = mix.second && mix.second_weight > 0.0;
  decision.involved = mix.fallback || first || second;
  // Least preferred first; on equal weights the later side wins, so an overlap switches at its midpoint.
  double best = mix.remainder();
  decision.winner = mix.fallback;
  if (first && mix.first_weight >= best) {
    decision.winner = mix.first;
    best = mix.first_weight;
  }
  if (second && mix.second_weight >= best) decision.winner = mix.second;
  return decision;
}

struct Run final {
  std::int32_t start{};
  std::int32_t end{};
  Decision decision;
};

// One composed exposure and where it came from: a clip's cycle and source index, or the layer's
// own exposure (no clip). `intact` is false when its start was cut.
struct Piece final {
  DrawingExposure exposure;
  const AnimationClip* clip{};
  std::int64_t cycle{};
  std::size_t index{};
  bool intact{};
};

struct Composition final {
  std::vector<Run> runs;
  std::vector<Piece> pieces;
};

std::vector<const AnimationClip*> sheet_clips(const Document& document, const Uuid& layer) {
  std::vector<const AnimationClip*> clips;
  for (const auto& clip : document.animation_clips()) {
    if (clip.layer) continue;
    const auto* source = document.find_animation_source(clip.source);
    const auto* sheet = source ? animation_clip_sheet(*source, clip, layer) : nullptr;
    if (sheet && !sheet->exposures.empty()) clips.push_back(&clip);
  }
  return clips;
}

bool shares_target(const AnimationClip& clip, const AnimationClip& other) {
  return std::ranges::any_of(other.bindings, [&](const AnimationClipBinding& binding) {
    return animation_clip_binding_for_target(clip, binding.target) != nullptr;
  });
}

bool fades(const Document& document, const AnimationClip& clip) {
  return clip.blend_in > 0.0 || clip.blend_out > 0.0 ||
         document.find_base_animation_track(clip.id, kAnimationClipBlendIn) ||
         document.find_base_animation_track(clip.id, kAnimationClipBlendOut);
}

// Decisions change only at clip edges, inside fades and across overlaps, so only those frames are
// decided one by one.
std::vector<Run> decision_runs(const Document& document, const Uuid& layer,
                               const std::vector<const AnimationClip*>& clips) {
  std::vector<const AnimationClip*> relevant;
  std::vector<std::int32_t> edges{-kFar, kFar};
  for (const auto& clip : document.animation_clips()) {
    if (clip.layer) continue;
    // A clip moving the same objects without exposures still crossfades with one carrying them.
    const bool carries = std::ranges::find(clips, &clip) != clips.end();
    if (!carries && std::ranges::none_of(clips, [&](const AnimationClip* held) { return shares_target(*held, clip); }))
      continue;
    relevant.push_back(&clip);
    edges.push_back(first_whole_frame(clip.start));
    edges.push_back(first_whole_frame(clip.end));
  }
  std::ranges::sort(edges);
  edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
  std::vector<Run> runs;
  const auto add = [&](std::int32_t start, std::int32_t end, Decision decision) {
    if (end <= start) return;
    if (!runs.empty() && runs.back().end == start && runs.back().decision == decision) {
      runs.back().end = end;
      return;
    }
    runs.push_back({start, end, decision});
  };
  for (std::size_t index = 0; index + 1 < edges.size(); ++index) {
    const auto start = edges[index];
    const auto end = edges[index + 1];
    // Coverage is constant between edges.
    std::size_t covering = 0;
    bool varies = false;
    for (const auto* clip : relevant) {
      if (!animation_clip_covers(*clip, start)) continue;
      ++covering;
      varies |= fades(document, *clip);
    }
    varies |= covering >= 2;
    if (!varies) {
      add(start, end, decide(document, layer, start == -kFar ? end - 1 : start));
      continue;
    }
    for (auto frame = start; frame < end; ++frame) add(frame, frame + 1, decide(document, layer, frame));
  }
  return runs;
}

// A clip's exposures mapped into scene frames and cut to [from, to).
void clip_pieces(const Document& document, const AnimationClip& clip, const AnimationSourceSheet& sheet,
                 std::int32_t from, std::int32_t to, std::vector<Piece>& out) {
  const auto exposures = animation_clip_bound_exposures(document, clip, sheet);
  const double rate = clip_rate(clip);
  if (rate <= 0.0) {
    // A one-frame source shows that frame wherever it plays.
    const auto at = std::ranges::find_if(exposures, [&](const DrawingExposure& exposure) {
      return exposure.start <= std::floor(clip.cycle_start) && std::floor(clip.cycle_start) < exposure.end;
    });
    if (at == exposures.end()) return;
    auto exposure = *at;
    exposure.start = from;
    exposure.end = to;
    exposure.tween.reset();
    out.push_back({exposure, &clip, 0, static_cast<std::size_t>(at - exposures.begin()), false});
    return;
  }
  std::vector<Piece> mapped;
  const auto map_cycle = [&](std::int64_t cycle, double low, double high) {
    const double shift = static_cast<double>(cycle) * clip.cycle_length;
    for (std::size_t index = 0; index < exposures.size(); ++index) {
      const double start = std::max<double>(exposures[index].start, low);
      const double end = std::min<double>(exposures[index].end, high);
      if (end <= start) continue;
      auto exposure = exposures[index];
      exposure.start = sampled_frame(animation_clip_scene_time(clip, start) + shift);
      exposure.end = sampled_frame(animation_clip_scene_time(clip, end) + shift);
      mapped.push_back({exposure, &clip, cycle, index, start == exposures[index].start});
    }
  };
  if (!clip.repeat) {
    // Without Repeat the mapping is not clamped, as tracks extrapolate.
    constexpr double infinity = std::numeric_limits<double>::infinity();
    map_cycle(0, -infinity, infinity);
  } else {
    // Repeat needs finite coverage, so the cycles around [from, to) are few.
    const auto first = static_cast<std::int64_t>(std::floor((from - clip.origin) / clip.cycle_length)) - 1;
    const auto last = static_cast<std::int64_t>(std::floor((to - clip.origin) / clip.cycle_length)) + 1;
    for (auto cycle = first; cycle <= last; ++cycle) map_cycle(cycle, clip.cycle_start, clip.cycle_end);
  }
  // A squeezed clip skips a drawing that no whole frame samples, so it keeps its length and stays
  // in step with the clip's keyed motion.
  for (auto& piece : mapped) {
    const auto start = std::max(piece.exposure.start, from);
    const auto end = std::min(piece.exposure.end, to);
    if (end <= start) continue;
    piece.intact = piece.intact && start == piece.exposure.start;
    piece.exposure.start = start;
    piece.exposure.end = end;
    out.push_back(std::move(piece));
  }
}

std::optional<Composition> compose(const Document& document, const Uuid& layer) {
  if (document.animation_clips().empty()) return std::nullopt;
  const auto* group = document.find_group(layer);
  if (!group || !group->drawing_sheet) return std::nullopt;
  const auto clips = sheet_clips(document, layer);
  if (clips.empty()) return std::nullopt;
  Composition composition;
  composition.runs = decision_runs(document, layer, clips);
  const auto& own = group->drawing_sheet->exposures;
  for (const auto& run : composition.runs) {
    if (const auto* clip = run.decision.winner) {
      const auto* source = document.find_animation_source(clip->source);
      if (const auto* sheet = source ? animation_clip_sheet(*source, *clip, layer) : nullptr)
        clip_pieces(document, *clip, *sheet, run.start, run.end, composition.pieces);
      continue;
    }
    for (std::size_t index = 0; index < own.size(); ++index) {
      const auto start = std::max(own[index].start, run.start);
      const auto end = std::min(own[index].end, run.end);
      if (end <= start) continue;
      auto exposure = own[index];
      exposure.start = start;
      exposure.end = end;
      composition.pieces.push_back({exposure, nullptr, 0, index, start == own[index].start});
    }
  }
  // A tween is kept only where it still runs into its own key cel B, uncut; one that would run into
  // another side's drawing holds instead, as a broken tween does.
  auto& pieces = composition.pieces;
  for (std::size_t index = 0; index < pieces.size(); ++index) {
    auto& piece = pieces[index];
    if (!piece.exposure.tween) continue;
    const auto* next = index + 1 < pieces.size() ? &pieces[index + 1] : nullptr;
    const bool kept = piece.intact && !piece.exposure.drawing.text().empty() && next && next->intact &&
                      next->clip == piece.clip && next->cycle == piece.cycle && next->index == piece.index + 1 &&
                      !next->exposure.drawing.text().empty() && next->exposure.drawing != piece.exposure.drawing;
    if (!kept) piece.exposure.tween.reset();
  }
  return composition;
}

std::vector<DrawingExposure> exposures_of(const Composition& composition) {
  std::vector<DrawingExposure> exposures;
  exposures.reserve(composition.pieces.size());
  for (const auto& piece : composition.pieces) exposures.push_back(piece.exposure);
  return exposures;
}

std::vector<std::pair<std::int32_t, std::int32_t>> involved_spans(const Composition& composition) {
  std::vector<std::pair<std::int32_t, std::int32_t>> spans;
  for (const auto& run : composition.runs) {
    if (!run.decision.involved) continue;
    if (!spans.empty() && spans.back().second == run.start) spans.back().second = run.end;
    else spans.emplace_back(run.start, run.end);
  }
  return spans;
}

const DrawingExposure* exposure_at(const std::vector<DrawingExposure>& exposures, std::int32_t frame) noexcept {
  const auto after = std::ranges::upper_bound(exposures, frame, {}, &DrawingExposure::start);
  if (after == exposures.begin()) return nullptr;
  const auto& candidate = *std::prev(after);
  return frame < candidate.end ? &candidate : nullptr;
}

// Frame intervals where the two exposure lists differ: another exposure, drawing, tween or extent.
std::vector<std::pair<std::int32_t, std::int32_t>> changed_intervals(const std::vector<DrawingExposure>& before,
                                                                     const std::vector<DrawingExposure>& after) {
  std::vector<std::int32_t> edges;
  edges.reserve(2 * (before.size() + after.size()));
  for (const auto* list : {&before, &after})
    for (const auto& exposure : *list) {
      edges.push_back(exposure.start);
      edges.push_back(exposure.end);
    }
  std::ranges::sort(edges);
  edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
  std::vector<std::pair<std::int32_t, std::int32_t>> changed;
  for (std::size_t index = 0; index + 1 < edges.size(); ++index) {
    const auto* old_exposure = exposure_at(before, edges[index]);
    const auto* new_exposure = exposure_at(after, edges[index]);
    const bool same = old_exposure && new_exposure ? *old_exposure == *new_exposure : old_exposure == new_exposure;
    if (same) continue;
    if (!changed.empty() && changed.back().second == edges[index]) changed.back().second = edges[index + 1];
    else changed.emplace_back(edges[index], edges[index + 1]);
  }
  return changed;
}

// True when both lists show the same drawing and tween in-between on every whole frame.
bool same_frames(const std::vector<DrawingExposure>& left, const std::vector<DrawingExposure>& right) {
  DrawingSheetIntent a;
  DrawingSheetIntent b;
  a.exposures = left;
  b.exposures = right;
  std::vector<std::int32_t> edges;
  for (const auto* list : {&left, &right})
    for (const auto& exposure : *list) {
      edges.push_back(exposure.start);
      edges.push_back(exposure.end);
    }
  std::ranges::sort(edges);
  edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
  for (std::size_t index = 0; index + 1 < edges.size(); ++index) {
    const auto start = edges[index];
    const auto end = edges[index + 1];
    const auto tween_a = drawing_tween_at(a, start);
    const auto tween_b = drawing_tween_at(b, start);
    if (exposed_drawing(a, start) != exposed_drawing(b, start)) return false;
    // In-betweens change inside the segment; holds do not.
    if (!tween_a && !tween_b) continue;
    for (auto frame = start; frame < end; ++frame) {
      const auto x = drawing_tween_at(a, frame);
      const auto y = drawing_tween_at(b, frame);
      if (x.has_value() != y.has_value()) return false;
      if (x && (x->from != y->from || x->to != y->to || std::abs(x->progress - y->progress) > 1e-9)) return false;
    }
  }
  return true;
}

// Removes a clip's cells from an edited copy of the composed exposures: cells left where they were, and
// cells a ripple carried along, which means every clip cell from the first moved one on, shifted by one
// delta, where the first moved one is the first clip cell of its span. Returns the frame of a clip cell
// changed in any other way (a drag, a trim, another drawing), which the edit cannot make.
std::optional<std::int32_t> drop_clip_cells(const std::vector<DrawingExposure>& clip_cells,
                                            const std::vector<std::pair<std::int32_t, std::int32_t>>& spans,
                                            std::vector<DrawingExposure>& edited) {
  // Marks in `taken` the cells of `edited` matching clip cells [from, end) shifted by `delta`.
  const auto match = [&](std::size_t from, std::int64_t delta, std::vector<bool>& taken) {
    for (std::size_t index = from; index < clip_cells.size(); ++index) {
      const auto& cell = clip_cells[index];
      const auto found = std::ranges::find_if(edited, [&](const DrawingExposure& candidate) {
        const auto at = static_cast<std::size_t>(&candidate - edited.data());
        return !taken[at] && std::int64_t(candidate.start) == cell.start + delta &&
               std::int64_t(candidate.end) == cell.end + delta && candidate.drawing == cell.drawing &&
               candidate.tween == cell.tween;
      });
      if (found == edited.end()) return index;
      taken[static_cast<std::size_t>(found - edited.begin())] = true;
    }
    return clip_cells.size();
  };
  const auto keep_untaken = [&](const std::vector<bool>& taken) {
    std::vector<DrawingExposure> kept;
    for (std::size_t index = 0; index < edited.size(); ++index)
      if (!taken[index]) kept.push_back(edited[index]);
    edited = std::move(kept);
  };
  std::vector<bool> taken(edited.size());
  // The cells left where they were, up to the first one that moved.
  const auto first_moved = match(0, 0, taken);
  if (first_moved == clip_cells.size()) {
    keep_untaken(taken);
    return std::nullopt;
  }
  const auto& first = clip_cells[first_moved];
  // A ripple starts before the clip's cells, so it carries the first cell of a span with it.
  const auto span = std::ranges::find_if(spans, [&](const auto& entry) {
    return entry.first <= first.start && first.start < entry.second;
  });
  if (first_moved > 0 && span != spans.end() && clip_cells[first_moved - 1].start >= span->first) return first.start;
  // Each place the first moved cell could have gone; every later clip cell must follow by the same delta.
  for (const auto& moved : edited) {
    if (moved.drawing != first.drawing || moved.tween != first.tween ||
        moved.end - moved.start != first.end - first.start || moved.start == first.start)
      continue;
    auto trial = taken;
    if (match(first_moved, std::int64_t(moved.start) - first.start, trial) != clip_cells.size()) continue;
    keep_untaken(trial);
    return std::nullopt;
  }
  return first.start;
}

std::string plays_message(const Document& document, const AnimationClip& clip) {
  return "Clip \"" + animation_clip_name(document, clip) +
         "\" plays this layer's drawings here. Use Edit Source on the clip to change its exposures.";
}

}  // namespace

const AnimationSourceSheet* animation_source_sheet(const AnimationSource& source, const Uuid& slot) noexcept {
  const auto found = std::ranges::find(source.sheets, slot, &AnimationSourceSheet::layer);
  return found == source.sheets.end() ? nullptr : &*found;
}

const AnimationSourceSheet* animation_clip_sheet(const AnimationSource& source, const AnimationClip& clip,
                                                 const Uuid& layer) noexcept {
  const auto* binding = animation_clip_binding_for_target(clip, layer);
  return binding ? animation_source_sheet(source, binding->slot) : nullptr;
}

std::vector<DrawingExposure> animation_clip_bound_exposures(const Document& document, const AnimationClip& clip,
                                                            const AnimationSourceSheet& sheet) {
  auto exposures = sheet.exposures;
  for (auto& exposure : exposures) {
    if (exposure.drawing.text().empty()) continue;
    const auto* binding = animation_clip_binding_for_slot(clip, exposure.drawing);
    if (!binding || !document.contains_node(binding->target)) {
      exposure.drawing = Uuid{};
      exposure.tween.reset();
      continue;
    }
    exposure.drawing = binding->target;
  }
  return exposures;
}

std::optional<std::vector<DrawingExposure>> animation_clip_composed_exposures(const Document& document,
                                                                              const Uuid& layer) {
  const auto composition = compose(document, layer);
  if (!composition) return std::nullopt;
  return exposures_of(*composition);
}

std::vector<std::pair<std::int32_t, std::int32_t>> animation_clip_sheet_spans(const Document& document,
                                                                              const Uuid& layer) {
  const auto composition = compose(document, layer);
  return composition ? involved_spans(*composition) : std::vector<std::pair<std::int32_t, std::int32_t>>{};
}

bool drawing_sheet_edits_source(const Document& document, const Uuid& layer) noexcept {
  const auto* edited = animation_clip_source_edit(document);
  if (!edited || edited->layer) return false;
  const auto* source = document.find_animation_source(edited->source);
  return source && animation_clip_sheet(*source, *edited, layer);
}

std::int32_t drawing_sheet_frame(const Document& document, const Uuid& layer, std::int32_t scene_frame) noexcept {
  if (!drawing_sheet_edits_source(document, layer)) return scene_frame;
  // The source frame a scene frame samples, as composition does.
  return clamped_frame(std::floor(animation_clip_edit_frame(document, scene_frame) + 1e-9));
}

std::optional<DrawingSheetIntent> drawing_sheet_for_edit(const Document& document, const Uuid& layer) {
  const auto* group = document.find_group(layer);
  if (!group || !group->drawing_sheet) return std::nullopt;
  auto sheet = *group->drawing_sheet;
  if (drawing_sheet_edits_source(document, layer)) {
    const auto& edited = *animation_clip_source_edit(document);
    const auto& source = *document.find_animation_source(edited.source);
    sheet.exposures = animation_clip_bound_exposures(document, edited, *animation_clip_sheet(source, edited, layer));
    return sheet;
  }
  if (auto composed = animation_clip_composed_exposures(document, layer)) sheet.exposures = std::move(*composed);
  return sheet;
}

std::string animation_clip_drawing_delete_refusal(const Document& document, const std::vector<Uuid>& deleted) {
  const auto removed = [&](const Uuid& id) {
    for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor))
      if (std::ranges::find(deleted, *cursor) != deleted.end()) return true;
    return false;
  };
  for (const auto& clip : document.animation_clips()) {
    const auto* source = document.find_animation_source(clip.source);
    if (!source || clip.layer) continue;
    for (const auto& sheet : source->sheets) {
      const auto* layer = animation_clip_binding_for_slot(clip, sheet.layer);
      // Deleting the whole Drawing Layer leaves the clip's diagnostic, as for any bound object.
      if (!layer || !document.contains_node(layer->target) || removed(layer->target)) continue;
      for (const auto& exposure : sheet.exposures) {
        const auto* drawing = exposure.drawing.text().empty() ? nullptr : animation_clip_binding_for_slot(clip, exposure.drawing);
        if (!drawing || std::ranges::find(deleted, drawing->target) == deleted.end()) continue;
        return "Clip \"" + animation_clip_name(document, clip) + "\" still shows this drawing of " +
               object_name(document, layer->target) +
               ". Flatten the clip, or change its exposures in Edit Source, before deleting it.";
      }
    }
  }
  return {};
}

void append_animation_clip_sheet_samples(const Document& document, double frame, std::vector<AnimationSample>& samples,
                                         const std::function<bool(const Uuid&)>& include_owner) {
  std::vector<Uuid> layers;
  for (const auto& clip : document.animation_clips()) {
    const auto* source = clip.layer ? nullptr : document.find_animation_source(clip.source);
    if (!source) continue;
    for (const auto& sheet : source->sheets) {
      const auto* binding = animation_clip_binding_for_slot(clip, sheet.layer);
      if (binding && std::ranges::find(layers, binding->target) == layers.end()) layers.push_back(binding->target);
    }
  }
  for (const auto& layer : layers) {
    if (include_owner && !include_owner(layer)) continue;
    auto composed = animation_clip_composed_exposures(document, layer);
    if (!composed) continue;
    DrawingSheetIntent timing;
    timing.exposures = std::move(*composed);
    // What shows at this frame, so a held drawing keeps its evaluated branch.
    std::string state = exposed_drawing(timing, frame).text();
    if (const auto tween = drawing_tween_at(timing, frame))
      state += "|" + tween->id.text() + "|" + tween->to.text() + "|" + std::to_string(tween->progress);
    samples.push_back({derived_channel_id(layer, kAnimationClipDrawingExposures), layer,
                       std::string(kAnimationClipDrawingExposures), AnimationValue{std::move(state)}});
  }
}

void apply_animation_clip_sheet_sample(Document& snapshot, const AnimationSample& sample) {
  // Composition reads the layer's own exposures; applying it again gives the same result.
  auto composed = animation_clip_composed_exposures(snapshot, sample.owner);
  if (!composed) return;
  if (auto* group = snapshot.mutable_find<GroupIntent>(sample.owner); group && group->drawing_sheet)
    group->drawing_sheet->exposures = std::move(*composed);
}

std::string flatten_animation_clip_sheets(const Document& original, const AnimationClip& clip, Document& candidate,
                                          std::vector<Uuid>& owners) {
  const auto* source = clip.layer ? nullptr : original.find_animation_source(clip.source);
  if (!source) return {};
  for (const auto& sheet : source->sheets) {
    const auto* binding = animation_clip_binding_for_slot(clip, sheet.layer);
    if (!binding || sheet.exposures.empty()) continue;
    const auto layer = binding->target;
    const auto* group = candidate.find_group(layer);
    const auto composition = compose(original, layer);
    if (!group || !group->drawing_sheet || !composition) continue;
    // The frames this clip shows come back into the exposures in use (the active take).
    DrawingSheetIntent updated;
    updated.exposures = group->drawing_sheet->exposures;
    for (const auto& run : composition->runs)
      if (run.decision.winner == &clip) remove_drawing_exposure(updated, run.start, run.end);
    std::set<std::string> tweens;
    for (const auto& exposure : updated.exposures)
      if (exposure.tween) tweens.insert(exposure.tween->id.text());
    for (const auto& piece : composition->pieces) {
      if (piece.clip != &clip) continue;
      auto exposure = piece.exposure;
      // Each repeated cycle's tween becomes its own.
      if (exposure.tween && !tweens.insert(exposure.tween->id.text()).second) exposure.tween->id = make_uuid_v7();
      if (!assign_drawing_exposure(updated, exposure))
        return "Flatten cannot write the drawings of " + object_name(original, layer) + ": the timing is out of range.";
    }
    auto replacement = *group;
    replacement.drawing_sheet->exposures = std::move(updated.exposures);
    if (!valid_drawing_sheet(*replacement.drawing_sheet) || !candidate.replace_group(layer, std::move(replacement)))
      return "Flatten cannot write the drawings of " + object_name(original, layer) + ".";
    const auto* written = candidate.find_group(layer);
    const auto now = animation_clip_composed_exposures(candidate, layer).value_or(written->drawing_sheet->exposures);
    if (!same_frames(exposures_of(*composition), now))
      return "Flatten cannot keep the drawings of " + object_name(original, layer) +
             " exactly: another clip blends with this one there. Nothing changed.";
    if (std::ranges::find(owners, layer) == owners.end()) owners.push_back(layer);
  }
  return {};
}

std::string Document::set_drawing_sheet(const Uuid& layer, DrawingSheetIntent sheet) {
  const auto* group = find_group(layer);
  if (!group || !group->drawing_sheet) return "That Drawing Layer no longer exists.";
  if (!valid_drawing_sheet(sheet)) return "That drawing timing is not valid.";
  const auto& own = *group->drawing_sheet;
  const bool takes_changed = sheet.takes != own.takes || sheet.active_take != own.active_take;
  if (drawing_sheet_edits_source(*this, layer)) {
    // Edit Source: the exposures go to the source in source frames, everything else to the layer.
    if (takes_changed) return "Finish editing the clip source (Back in the Timeline) before changing takes.";
    const auto& edited = *animation_clip_source_edit(*this);
    const auto clip_id = edited.id;
    const auto source_id = edited.source;
    const auto layer_slot = animation_clip_binding_for_target(edited, layer)->slot;
    std::vector<AnimationClipBinding> added;
    auto exposures = sheet.exposures;
    for (auto& exposure : exposures) {
      if (exposure.drawing.text().empty()) continue;
      if (const auto* binding = animation_clip_binding_for_target(edited, exposure.drawing)) {
        exposure.drawing = binding->slot;
        continue;
      }
      // A drawing new to the clip binds as itself.
      if (parent_of(exposure.drawing) != std::optional{layer}) return "That drawing is not part of this Drawing Layer.";
      if (animation_clip_binding_for_slot(edited, exposure.drawing))
        return "Clip \"" + animation_clip_name(*this, edited) + "\" cannot bind that drawing.";
      if (std::ranges::find(added, exposure.drawing, &AnimationClipBinding::slot) == added.end())
        added.push_back({exposure.drawing, exposure.drawing});
    }
    auto replacement = *group;
    sheet.exposures = own.exposures;
    replacement.drawing_sheet = std::move(sheet);
    if (!(replacement == *group) && !replace_group(layer, std::move(replacement)))
      return "That Drawing Layer change was rejected.";
    auto& library = mutable_animation_clip_library();
    auto& source = *std::ranges::find(library.sources, source_id, &AnimationSource::id);
    std::ranges::find(source.sheets, layer_slot, &AnimationSourceSheet::layer)->exposures = std::move(exposures);
    auto& clip = *std::ranges::find(library.clips, clip_id, &AnimationClip::id);
    for (auto& binding : added) clip.bindings.push_back(std::move(binding));
    mark_object_changed(animation_source_targets(source_id));
    return {};
  }
  auto replacement = *group;
  // A take switch under a clip is allowed and changes nothing where the clip plays.
  if (const auto composition = compose(*this, layer); composition && !takes_changed) {
    // The editors worked on the composed exposures. A clip's cells are not the layer's: drop them from the
    // edit when they stayed put or a ripple carried them along, and refuse any other change to them.
    const auto spans = involved_spans(*composition);
    const auto refusal = [&](std::int32_t frame) {
      const auto* clip = animation_clip_resolving(*this, std::nullopt, layer, kAnimationClipDrawingExposures, frame);
      return clip ? plays_message(*this, *clip) : std::string("A clip plays this layer's drawings here.");
    };
    std::vector<DrawingExposure> shown;
    std::vector<DrawingExposure> clip_cells;
    for (const auto& piece : composition->pieces) (piece.clip ? clip_cells : shown).push_back(piece.exposure);
    auto edited = sheet.exposures;
    if (const auto moved = drop_clip_cells(clip_cells, spans, edited)) return refusal(*moved);
    // The frames a clip plays must stay as they are.
    const auto changed = changed_intervals(shown, edited);
    for (const auto& [start, end] : changed)
      for (const auto& [from, to] : spans) {
        if (to <= start || from >= end) continue;
        return refusal(std::max(start, from));
      }
    // Elsewhere the change goes into the layer's own exposures.
    DrawingSheetIntent updated;
    updated.exposures = own.exposures;
    for (const auto& [start, end] : changed) {
      remove_drawing_exposure(updated, start, end);
      for (const auto& exposure : edited) {
        if (exposure.end <= start || exposure.start >= end) continue;
        auto part = exposure;
        part.start = std::max(exposure.start, start);
        part.end = std::min(exposure.end, end);
        if (!assign_drawing_exposure(updated, part)) return "That drawing timing is not valid.";
      }
    }
    sheet.exposures = std::move(updated.exposures);
  }
  replacement.drawing_sheet = std::move(sheet);
  if (replacement == *group) return {};
  if (!replace_group(layer, std::move(replacement))) return "That Drawing Layer change was rejected.";
  return {};
}

}  // namespace vecto::core
