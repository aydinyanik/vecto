#include "puzzle_evaluator.hpp"

#include "effector_field_evaluator.hpp"
#include "generate_field_sampling.hpp"
#include "generated_selection_evaluation.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/work_pool.hpp"
#include "vecto/geometry/puzzle.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

// Copies of child items across all pieces, as Circle Packer budgets its output.
constexpr std::size_t kPuzzleItemBudget = 262'144;

bool within(const Document& document, const Uuid& node, const Uuid& root) {
  for (std::optional<Uuid> cursor{node}; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == root) return true;
  return false;
}

// Whether `item` belongs to the subtree of an active Puzzle reference, which is an
// input of the layout and never part of the cut content (like Maze cutters).
bool referenced_item(const Document& document, const std::vector<Uuid>& references, const DrawItem& item) {
  return std::ranges::any_of(references, [&](const Uuid& root) {
    return within(document, item.owner, root) || within(document, item.source, root) ||
        within(document, item.instance_source_root, root);
  });
}

std::vector<Uuid> active_references(const PuzzleIntent& puzzle) {
  std::vector<Uuid> result;
  if (puzzle.outline == PuzzleOutline::custom && puzzle.outline_shape) result.push_back(*puzzle.outline_shape);
  if (puzzle.layout == PuzzleLayout::cut_lines && puzzle.cut_lines) result.push_back(*puzzle.cut_lines);
  if (puzzle.tab_style == PuzzleTabStyle::custom && puzzle.tab_profile) result.push_back(*puzzle.tab_profile);
  return result;
}

CanonicalPath rectangle_path(Rect rect) {
  CanonicalPath path;
  path.elements.reserve(5);
  path.elements.push_back({PathVerb::move, {Point{rect.x, rect.y}}});
  path.elements.push_back({PathVerb::line, {Point{rect.x + rect.width, rect.y}}});
  path.elements.push_back({PathVerb::line, {Point{rect.x + rect.width, rect.y + rect.height}}});
  path.elements.push_back({PathVerb::line, {Point{rect.x, rect.y + rect.height}}});
  path.elements.push_back({PathVerb::close, {}});
  path.bounds = rect;
  return path;
}

bool has_closed_contour(const CanonicalPath& path) {
  return std::ranges::any_of(path.elements, [](const PathElement& element) { return element.verb == PathVerb::close; });
}

// Generator-local filled silhouettes of one child item: its filled path, its stroked
// area and, for images, text without outlines and other content, the placed rectangle.
void append_silhouettes(const DrawItem& item, AffineTransform to_local,
                        std::vector<std::shared_ptr<const CanonicalPath>>& output) {
  const auto add = [&](std::shared_ptr<const CanonicalPath> path) {
    if (auto local = transform_canonical_path(path, to_local); local && !local->elements.empty())
      output.push_back(std::move(local));
  };
  if (!item.image_key.empty() || !item.path || item.path->elements.empty()) {
    if (item.local_bounds.width > 0 && item.local_bounds.height > 0)
      add(std::make_shared<const CanonicalPath>(rectangle_path(item.local_bounds)));
    return;
  }
  bool filled = false;
  bool stroked = false;
  const auto stroke = [&](double width, StrokeCap cap, StrokeJoin join, double miter) {
    if (width <= 0) return;
    auto outline = expand_canonical_stroke(*item.path, width, cap, join, miter);
    if (outline.elements.empty()) return;
    add(std::make_shared<const CanonicalPath>(std::move(outline)));
    stroked = true;
  };
  if (item.appearance_resolved) {
    for (const auto& entry : item.appearance_program) {
      if (entry.tag) continue;
      if (entry.kind == AppearanceEntryKind::fill) filled = true;
      if (entry.kind == AppearanceEntryKind::stroke)
        stroke(entry.stroke_width, entry.stroke_cap, entry.stroke_join, entry.miter_limit);
    }
  } else if (item.role == DrawRole::stroke && item.stroke) {
    stroke(item.stroke->width, item.stroke->cap, StrokeJoin::round, 4.0);
  } else {
    filled = true;
  }
  // A closed shape without paint still bounds the puzzle by its area.
  if ((filled || !stroked) && has_closed_contour(*item.path)) add(item.path);
}

std::shared_ptr<const CanonicalPath> united_region(std::vector<std::shared_ptr<const CanonicalPath>> operands,
                                                   EvaluationQuality quality) {
  if (operands.empty()) return {};
  BooleanEvaluationOptions options;
  options.quality = quality;
  auto result = evaluate_boolean_paths(operands, BooleanMode::union_, options);
  if (!result.path || result.path->elements.empty()) return {};
  return result.path;
}

ContentFingerprint operands_fingerprint(const std::vector<std::shared_ptr<const CanonicalPath>>& operands) {
  ContentHasher hasher;
  hasher << operands.size();
  for (const auto& operand : operands) hasher << path_fingerprint(*operand);
  return hasher.finish();
}

std::vector<std::shared_ptr<const CanonicalPath>> reference_paths(const GeometryReferenceResolver& geometry,
                                                                  const std::optional<Uuid>& reference,
                                                                  AffineTransform inverse_world) {
  std::vector<std::shared_ptr<const CanonicalPath>> result;
  if (!reference || !geometry) return result;
  for (const auto& item : geometry(*reference)) {
    if (!item.path || item.path->elements.empty()) continue;
    if (auto local = transform_canonical_path(item.path, compose(inverse_world, item.world_matrix)))
      result.push_back(std::move(local));
  }
  return result;
}

ContentFingerprint layout_fingerprint(const geometry::PuzzleLayoutInput& input, const PuzzleIntent& intent) {
  ContentHasher hasher;
  hasher << path_fingerprint(input.region) << input.cut_lines.size();
  for (const auto& path : input.cut_lines) hasher << path_fingerprint(path);
  hasher << input.tab_profile.has_value();
  if (input.tab_profile) hasher << path_fingerprint(*input.tab_profile);
  hasher << intent.outline << intent.layout << intent.columns << intent.rows << intent.piece_count
         << intent.flow_strength << intent.jitter << intent.seed << intent.inset_border << intent.border_width
         << intent.border_cuts << intent.border_pieces << intent.tab_style << intent.tab_size << intent.tab_neck
         << intent.tab_height << intent.tab_position << intent.tab_variation << intent.minimum_edge << intent.gap
         << intent.output;
  return hasher.finish();
}

// A piece no Effector moved, recolored or reordered, and no member selection names.
// Such pieces still tile their uncut content, so they are drawn together.
bool untouched_piece(const EffectorOccurrence& occurrence, const AffineTransform& placement,
                     const GenerateModifierIntent& generator) {
  const auto member = "occurrence:" + std::to_string(occurrence.occurrence_index);
  for (const auto& resource : generator.cloner_components)
    if (std::ranges::find(resource.member_ids, member) != resource.member_ids.end()) return false;
  return occurrence.transform == placement && occurrence.opacity == 1.0 && occurrence.hue == 0.0 &&
      occurrence.saturation == 0.0 && occurrence.lightness == 0.0 && occurrence.value == 1.0 &&
      occurrence.color == Color{255, 255, 255, 255} && occurrence.time_offset == 0.0 &&
      occurrence.draw_order == 0.0 && occurrence.depth == SpatialTransformIntent{};
}

// All given piece outlines as one even-odd path: pieces never overlap, so this is
// their union, including the holes of pieces around an outline hole.
std::shared_ptr<const CanonicalPath> combined_outline(const std::vector<geometry::PuzzlePiece>& pieces,
                                                      const std::vector<std::size_t>& indices) {
  auto combined = std::make_shared<CanonicalPath>();
  combined->fill_rule = FillRule::even_odd;
  std::optional<Rect> bounds;
  for (const auto index : indices) {
    const auto& outline = pieces[index].outline;
    combined->elements.insert(combined->elements.end(), outline.elements.begin(), outline.elements.end());
    bounds = bounds ? united(*bounds, outline.bounds) : outline.bounds;
  }
  combined->bounds = bounds.value_or(Rect{});
  return combined;
}

}  // namespace

// The last silhouette union and layout of up to four Puzzles; Field-driven layouts
// are recomputed every evaluation because their samples can change over time.
struct PuzzleCache {
  struct Entry {
    ContentFingerprint operands{};
    std::shared_ptr<const CanonicalPath> region;
    ContentFingerprint layout_key{};
    std::shared_ptr<const geometry::PuzzleLayoutResult> layout;
    // All pieces as one clip path, kept with `layout` so the renderer's path cache hits.
    std::shared_ptr<const geometry::PuzzleLayoutResult> combined_layout;
    std::shared_ptr<const CanonicalPath> combined;
  };
  std::map<std::string, Entry> entries;
};

std::vector<DrawItem> evaluate_puzzle(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generator, const Uuid& owner, AffineTransform world,
    const std::vector<DrawItem>& children, const GeometryReferenceResolver& geometry,
    const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio,
    EvaluationQuality quality, std::optional<EvaluationWarning>& warning,
    std::shared_ptr<PuzzleCache>& storage) {
  const auto& puzzle = generator.puzzle;
  const auto references = active_references(puzzle);
  std::vector<const DrawItem*> content;
  for (const auto& item : children)
    if (!referenced_item(document, references, item)) content.push_back(&item);
  // Children stay uncut whenever the Puzzle cannot produce a complete result.
  const auto uncut = [&](std::string message) {
    warning = EvaluationWarning{generator.id, std::move(message), false};
    std::vector<DrawItem> output;
    for (const auto* item : content) output.push_back(*item);
    return output;
  };
  const auto inverse_world = inverse(world);
  if (!inverse_world || !valid_puzzle_intent(puzzle)) return uncut("Puzzle has invalid settings");

  if (!storage) storage = std::make_shared<PuzzleCache>();
  const auto key = document.id().text() + "/" + generator.id.text();
  if (!storage->entries.contains(key) && storage->entries.size() >= 4)
    storage->entries.erase(storage->entries.begin());
  auto& cache = storage->entries[key];

  // Outline: Content silhouettes, the children's bounding box, or the Custom shape.
  std::optional<Rect> content_bounds;
  std::vector<std::shared_ptr<const CanonicalPath>> silhouettes;
  for (const auto* item : content) {
    if (!item->paint_visible) continue;
    const auto bounds = transformed_bounds(item->visual_bounds, *inverse_world);
    content_bounds = content_bounds ? united(*content_bounds, bounds) : bounds;
    if (puzzle.outline == PuzzleOutline::content)
      append_silhouettes(*item, compose(*inverse_world, item->world_matrix), silhouettes);
  }
  std::shared_ptr<const CanonicalPath> region;
  if (puzzle.outline == PuzzleOutline::content && !silhouettes.empty()) {
    const auto fingerprint = operands_fingerprint(silhouettes);
    if (!cache.region || cache.operands != fingerprint) {
      cache.region = united_region(std::move(silhouettes), quality);
      cache.operands = fingerprint;
    }
    region = cache.region;
  } else if (puzzle.outline == PuzzleOutline::custom) {
    region = united_region(reference_paths(geometry, puzzle.outline_shape, *inverse_world), quality);
  }
  // A missing or empty outline falls back to Bounding Box.
  if (!region || region->elements.empty()) {
    if (!content_bounds || content_bounds->width <= 0 || content_bounds->height <= 0) return uncut("Puzzle has no content to cut");
    region = std::make_shared<const CanonicalPath>(rectangle_path(*content_bounds));
  }

  geometry::PuzzleLayoutInput input;
  input.region = *region;
  if (puzzle.layout == PuzzleLayout::cut_lines)
    for (const auto& path : reference_paths(geometry, puzzle.cut_lines, *inverse_world)) input.cut_lines.push_back(*path);
  if (puzzle.tab_style == PuzzleTabStyle::custom)
    if (const auto profile = reference_paths(geometry, puzzle.tab_profile, *inverse_world); !profile.empty())
      input.tab_profile = *profile.front();
  geometry::GenerateEvaluationContext context;
  context.quality = quality;
  context.time_seconds = time_seconds;
  context.host_to_document = world;
  const std::vector<CanonicalPath> field_paths{input.region};
  const auto& region_bounds = input.region.bounds;
  GenerateFieldSampling fields(generator, field_paths, {},
      {region_bounds.x + region_bounds.width * 0.5, region_bounds.y + region_bounds.height * 0.5});
  const bool field_driven = std::ranges::any_of(
      std::array<std::string_view, 5>{geometry::kPuzzleJitter, geometry::kPuzzleTabSize, geometry::kPuzzleTabHeight,
                                      geometry::kPuzzleTabVariation, geometry::kPuzzleGap},
      [&](std::string_view target) { return !field_layers_for_target(generator.field_assignments, target).empty(); });
  if (field_driven) {
    if (!fields.bind(eval, document, *inverse_world, context)) return uncut("Puzzle Field is unavailable");
    input.context = &context;
  }
  // Cut Lines output never draws the pieces, so their Gap offsets are skipped.
  input.apply_gap = puzzle.output != PuzzleOutput::cut_lines;
  // Gap costs one Boolean per piece; large puzzles spread them over the shared pool.
  input.parallel = [](std::size_t count, const std::function<void(std::size_t, std::size_t)>& task) {
    if (count < 16) {
      task(0, count);
      return;
    }
    const auto chunks = std::min<std::size_t>(64, (count + 7) / 8);
    parallel_work(chunks, count * 65536, [&](std::size_t chunk) {
      task(count * chunk / chunks, count * (chunk + 1) / chunks);
    });
  };
  std::shared_ptr<const geometry::PuzzleLayoutResult> layout;
  const auto layout_key = layout_fingerprint(input, puzzle);
  if (!field_driven && cache.layout && cache.layout_key == layout_key) {
    layout = cache.layout;
  } else {
    layout = std::make_shared<const geometry::PuzzleLayoutResult>(geometry::make_puzzle_layout(input, puzzle));
    cache.layout = field_driven ? nullptr : layout;
    cache.layout_key = layout_key;
  }
  if (layout->overflow)
    return uncut("Puzzle exceeds 10 000 pieces or its segment budget; lower Columns, Rows or Piece Count");
  const auto& pieces = layout->pieces;

  std::vector<DrawItem> output;
  const bool draw_pieces = puzzle.output != PuzzleOutput::cut_lines;
  if (draw_pieces && !pieces.empty()) {
    if (content.size() * pieces.size() > kPuzzleItemBudget)
      return uncut("Puzzle exceeds its 262144-item output budget; use fewer pieces or simpler children");
    // Each piece starts at its own center; Effectors move it from there.
    std::vector<AffineTransform> placements;
    std::vector<std::uint32_t> indices;
    placements.reserve(pieces.size());
    indices.reserve(pieces.size());
    for (std::size_t index = 0; index < pieces.size(); ++index) {
      placements.push_back({1, 0, 0, 1, pieces[index].center.x, pieces[index].center.y});
      indices.push_back(static_cast<std::uint32_t>(index));
    }
    const auto anchor = [&](std::uint32_t member, std::uint32_t, GeneratedMemberAnchor which) {
      // Anchors are relative to the piece center; the effector evaluator applies the placement.
      if (member >= pieces.size()) return Point{};
      const auto& piece = pieces[member];
      const auto bounds = piece.outline.bounds;
      return resolve_generated_member_anchor(
          {bounds.x - piece.center.x, bounds.y - piece.center.y, bounds.width, bounds.height}, std::nullopt, which);
    };
    const GeneratorEffectorContext effectors{generator.cloner_effectors, generator.cloner_components,
        static_cast<std::int32_t>(puzzle.seed), [](std::uint32_t, std::uint32_t) { return 0U; }, anchor, {},
        generator.id};
    auto effected = evaluate_generator_effectors(eval, document, effectors, *inverse_world, placements, indices, 1,
                                                 probe, time_seconds, audio);
    if (!effected.complete) return uncut(effected.warning.value_or("Puzzle effectors could not be evaluated"));
    if (effected.warning) warning = EvaluationWarning{generator.id, *effected.warning, false};
    const auto artboard = document.owning_artboard(generator.id);
    const auto member_count = static_cast<std::uint32_t>(pieces.size());

    // Untouched pieces draw every child once under one combined clip; only pieces an
    // Effector or member selection changes are drawn as separate copies.
    std::vector<std::size_t> untouched;
    std::vector<bool> separate(effected.occurrences.size(), true);
    for (std::size_t at = 0; at < effected.occurrences.size(); ++at) {
      const auto index = effected.occurrences[at].occurrence_index;
      if (index < pieces.size() && untouched_piece(effected.occurrences[at], placements[index], generator)) {
        untouched.push_back(index);
        separate[at] = false;
      }
    }
    if (!untouched.empty()) {
      std::shared_ptr<const CanonicalPath> outline;
      if (untouched.size() == pieces.size() && cache.combined && cache.combined_layout == layout) {
        outline = cache.combined;
      } else {
        outline = combined_outline(pieces, untouched);
        if (untouched.size() == pieces.size() && !field_driven) {
          cache.combined = outline;
          cache.combined_layout = layout;
        }
      }
      auto combined_clip = std::make_shared<EvaluatedShapeClip>();
      combined_clip->paths.push_back({outline, world});
      combined_clip->bounds = transformed_bounds(outline->bounds, world);
      const std::shared_ptr<const EvaluatedShapeClip> clip = std::move(combined_clip);
      const auto piece_id = "/puzzle/" + generator.id.text() + "/untouched";
      for (const auto* original : content) {
        auto item = *original;
        if (item.source.text().empty()) item.source = original->owner;
        item.owner = owner;
        if (artboard) item.artboard_owner = artboard->id;
        item.generated_instance = true;
        for (auto& scope : item.composite_scopes) scope.object = Uuid{scope.object.text() + piece_id};
        ObjectCompositeScope piece_scope{Uuid{generator.id.text() + piece_id}, 1.0, BlendMode::pass_through};
        piece_scope.shape_clip = clip;
        item.composite_scopes.push_back(std::move(piece_scope));
        output.push_back(std::move(item));
      }
    }

    for (std::size_t at = 0; at < effected.occurrences.size(); ++at) {
      if (!separate[at]) continue;
      const auto& occurrence = effected.occurrences[at];
      const auto index = occurrence.occurrence_index;
      if (index >= pieces.size()) continue;
      const auto& piece = pieces[index];
      const AffineTransform to_center{1, 0, 0, 1, -piece.center.x, -piece.center.y};
      const auto delta = compose(world, compose(occurrence.transform, compose(to_center, *inverse_world)));
      const auto outline = std::make_shared<const CanonicalPath>(piece.outline);
      auto clip = std::make_shared<EvaluatedShapeClip>();
      clip->paths.push_back({outline, world});
      clip->bounds = transformed_bounds(outline->bounds, world);
      const auto piece_id = "/puzzle/" + generator.id.text() + "/" + std::to_string(piece.key);
      for (const auto* original : content) {
        auto item = *original;
        if (item.source.text().empty()) item.source = original->owner;
        item.owner = owner;
        if (artboard) item.artboard_owner = artboard->id;
        item.world_matrix = compose(delta, original->world_matrix);
        item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
        item.generated_instance = true;
        item.instance_index = index;
        item.instance_source_index = occurrence.source_index;
        item.member_index = index;
        item.member_count = member_count;
        for (auto& scope : item.composite_scopes) {
          scope.object = Uuid{scope.object.text() + piece_id};
          if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(delta, scope.clip_to_world);
        }
        // The piece clip is the outermost scope: it cuts the child's content and effects alike.
        ObjectCompositeScope piece_scope{Uuid{generator.id.text() + piece_id}, 1.0, BlendMode::pass_through};
        piece_scope.shape_clip = clip;
        piece_scope.clip_to_world = delta;
        item.composite_scopes.push_back(std::move(piece_scope));
        apply_effector_appearance(item, occurrence);
        item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
        item.visual_bounds = padded(item.transformed_bounds, 1.0);
        if (item.appearance_resolved) update_appearance_visual_bounds(item);
        select_generated_member(item, generator, index);
        output.push_back(std::move(item));
      }
    }
  }
  if (puzzle.output != PuzzleOutput::pieces && !layout->cut_lines.elements.empty()) {
    // Shared piece borders and the outline as one path in the generator's own Stroke.
    DrawItem lines;
    lines.owner = owner;
    if (owner != generator.id) lines.source = generator.id;
    if (const auto artboard = document.owning_artboard(generator.id)) lines.artboard_owner = artboard->id;
    lines.path = std::make_shared<const CanonicalPath>(layout->cut_lines);
    lines.world_matrix = world;
    lines.transform = decompose(world).value_or(TransformIntent{});
    lines.local_bounds = lines.path->bounds;
    lines.canonical_filled_region = false;
    lines.role = DrawRole::stroke;
    std::optional<EvaluationWarning> appearance_warning;
    if (document.appearance.appearance_of(generator.id))
      apply_appearance_program(document, generator.id, lines, &appearance_warning);
    if (appearance_warning && !warning) warning = std::move(appearance_warning);
    lines.transformed_bounds = transformed_bounds(lines.local_bounds, world);
    lines.visual_bounds = padded(lines.transformed_bounds, 1.0);
    if (lines.appearance_resolved) update_appearance_visual_bounds(lines);
    std::vector<DrawItem> line_items{std::move(lines)};
    select_draw_items(line_items, generator, "generated/result");
    output.push_back(std::move(line_items.front()));
  }
  return output;
}

}  // namespace vecto::core
