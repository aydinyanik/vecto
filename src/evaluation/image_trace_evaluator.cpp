#include "image_trace_evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "image_trace_cache.hpp"
#include "generated_selection_evaluation.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <numeric>

namespace vecto::core {
std::vector<DrawItem> evaluate_image_trace(const EvalContext& eval, const Document& document, const GenerateModifierIntent& generator,
    const Uuid& owner, AffineTransform world, std::span<const DrawItem> sources, const AppearanceProbeResolver& probe, double time_seconds,
    const SoundAudioResolver& audio, const AppearanceProbeRenderer& renderer, EvaluationQuality quality,
    EvaluationMetrics& metrics, std::optional<EvaluationWarning>& warning,
    std::shared_ptr<ImageTraceEvaluationCache>& cache) {
  const auto fail = [&](std::string message) {
    warning = EvaluationWarning{generator.id, std::move(message), false};
    return std::vector<DrawItem>{};
  };
  const auto inv = inverse(world);
  if (!inv) return fail("Image Trace requires an invertible generator transform");
  if (!cache) cache = std::make_shared<ImageTraceEvaluationCache>();
  struct Member final {
    const DrawItem* source{};
    geometry::ImageTraceRegion region;
    AffineTransform pixel_to_local;
    Point center;
  };
  std::vector<Member> members;
  bool found_image{};
  for (const auto& source : sources) {
    if (source.image_key.empty()) continue;
    found_image = true;
    if (!source.image_pixels) return fail("Image Trace is waiting for its child image to decode");
    auto pixels = source.image_pixels;
    auto bounds = source.local_bounds;
    if (source.filter_input || source.raster_warp || std::ranges::any_of(source.style_program, [](const auto& style) {
          return std::ranges::any_of(style.effects, [](const auto& effect) { return effect.enabled; });
        })) {
      if (!renderer.image) return fail("Image Trace needs the processed-image renderer for this source");
      RenderedImageRequest request;
      request.document = document.id();
      request.revision = document.mutation_revision();
      request.frame = eval.frame;
      request.quality = quality;
      request.source = std::make_shared<const DrawItem>(source);
      const auto rendered = renderer.image(request);
      if (rendered.pending) {
        warning = EvaluationWarning{generator.id, "Image Trace is preparing its processed image", false};
        auto pending = std::vector<DrawItem>(sources.begin(), sources.end());
        for (auto& item : pending) item.image_pending = true;
        return pending;
      }
      if (!rendered.pixels) return fail(rendered.warning.value_or("Image Trace processed image is unavailable"));
      pixels = rendered.pixels; bounds = rendered.bounds;
    }
    auto trace = cache->find(pixels, generator.image_trace);
    if (trace) ++metrics.generate_cache_hits;
    else {
      ++metrics.generate_cache_misses;
      auto decoded = pixels;
      if (decoded->half_rgba.empty() && decoded->external) decoded = decoded->external->cpu_pixels();
      if (!decoded || decoded->half_rgba.empty()) return fail("Image Trace requires native CPU pixels from the image decoder");
      // Includes native labels, antialias classifications and shared boundary
      // reconstruction/fitting scratch, rather than just the label image.
      const auto working_bytes = std::uint64_t(decoded->width)*decoded->height*128 + (32ULL << 20);
      auto scratch = PlaybackCache::instance().reserve(working_bytes);
      if (!scratch) return fail("Image Trace working memory exceeds the playback memory budget");
      // The shared pool; playback workers stay serial, so tracing cannot multiply the CPU budget.
      geometry::ImageTraceParallel parallel;
      if (decoded->half_rgba.size() >= 65536) parallel = [&](std::size_t count, const auto& task) {
        if (count < 1024) { task(0, count); return; }
        const auto chunks = std::min<std::size_t>(64, (count+511)/512);
        parallel_work(chunks, count * 64, [&](std::size_t chunk) {
          task(count*chunk/chunks, count*(chunk+1)/chunks);
        });
      };
      trace = std::make_shared<geometry::ImageTraceResult>(geometry::trace_image(*decoded, generator.image_trace, parallel));
      if (!trace->error.empty()) return fail(trace->error);
      cache->retain(pixels, generator.image_trace, trace);
    }
    const auto width = pixels->width, height = pixels->height;
    if (!width || !height) return fail("Image Trace source dimensions are empty");
    const AffineTransform pixel_to_image{bounds.width/width, 0, 0, bounds.height/height, bounds.x, bounds.y};
    const auto local = compose(*inv, compose(source.world_matrix, pixel_to_image));
    for (const auto& region : trace->regions) {
      const auto b = transformed_bounds(region.path->bounds, local);
      members.push_back({&source, region, local, {b.x+b.width/2, b.y+b.height/2}});
    }
    metrics.generate_output_segments += trace->elements;
  }
  if (!found_image) return fail("Image Trace needs a nested image child (select an image, then create Image Trace)");
  if (members.size() > 65536) return fail("Image Trace exceeds 65,536 generated curve members");
  std::vector<AffineTransform> placements;
  std::vector<std::uint32_t> indices(members.size());
  std::iota(indices.begin(), indices.end(), 0);
  for (const auto& member : members) placements.push_back({1, 0, 0, 1, member.center.x, member.center.y});
  const auto anchor = [&](std::uint32_t index, std::uint32_t, GeneratedMemberAnchor which) {
    if (index >= members.size()) return Point{};
    const auto& member = members[index];
    auto bounds = transformed_bounds(member.region.path->bounds, member.pixel_to_local);
    bounds.x -= member.center.x; bounds.y -= member.center.y;
    return resolve_generated_member_anchor(bounds, std::nullopt, which);
  };
  const GeneratorEffectorContext context{generator.cloner_effectors, generator.cloner_components,
      0, {}, anchor, {}, generator.id};
  const auto effected = evaluate_generator_effectors(eval, document, context, *inv, placements, indices, 1, probe, time_seconds, audio);
  if (!effected.complete) return fail(effected.warning.value_or("Image Trace effectors could not be evaluated"));
  if (effected.warning) warning = EvaluationWarning{generator.id, *effected.warning, false};
  std::vector<DrawItem> result;
  result.reserve(effected.occurrences.size());
  for (const auto& occurrence : effected.occurrences) {
    const auto index = occurrence.occurrence_index;
    if (index >= members.size()) continue;
    const auto& member = members[index];
    DrawItem item;
    item.owner = owner; item.source = member.source->owner;
    item.artboard_owner = member.source->artboard_owner;
    item.artboard_transform = member.source->artboard_transform;
    item.path = member.region.path; item.local_bounds = item.path->bounds;
    item.color = member.region.color;
    item.world_matrix = compose(world, compose(occurrence.transform,
        compose(AffineTransform{1, 0, 0, 1, -member.center.x, -member.center.y}, member.pixel_to_local)));
    item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
    item.generated_instance = true; item.instance_index = index;
    item.member_index = index; item.member_count = static_cast<std::uint32_t>(members.size());
    item.image_pending = member.source->image_pending;
    item.composite_scopes = member.source->composite_scopes;
    const auto source_inv = inverse(member.source->world_matrix);
    if (source_inv) {
      const auto moved = compose(world, compose(occurrence.transform,
          AffineTransform{1, 0, 0, 1, -member.center.x, -member.center.y}));
      const auto delta = compose(moved, *inv);
      for (auto& scope : item.composite_scopes) if (scope.clip || scope.shape_clip)
        scope.clip_to_world = compose(delta, scope.clip_to_world);
    }
    apply_effector_appearance(item, occurrence);
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    item.visual_bounds = item.transformed_bounds;
    select_generated_member(item, generator, index);
    result.push_back(std::move(item));
  }
  select_generated_instances(result, generator);
  return result;
}
} // namespace vecto::core
