#include "lens_flare_effect_evaluation.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/population_members.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spatial_viewport.hpp"

#include <algorithm>
#include <cmath>
#include <span>

namespace vecto::core {
namespace {
const EffectEntry* effect_intent(const Document& document, const EvaluatedStyleProgram& style, const EvaluatedEffect& effect) {
  if (const auto* entries = document.effects.effect_entries(style.definition, effect.effect))
    for (const auto& entry : *entries)
      if (entry.id == effect.effect) return &entry;
  return nullptr;
}

// A still image with nothing on it can be read directly. A video, a 3D image or an
// Image with FX or Masks changes what it shows, so it is captured like live artwork.
bool plain_still_image(const Document& document, const ImageIntent& image) {
  if (image.video || image.gltf || !document.masks.masks_of(image.id).empty()) return false;
  const auto* appearance = document.appearance.appearance_of(image.id);
  if (!appearance) return true;
  return std::ranges::none_of(appearance->style_tags, [&](const Uuid& id) {
    const auto* tag = document.appearance.find_style_tag(id);
    const auto* style = tag && tag->enabled ? document.appearance.find_style_definition(tag->definition) : nullptr;
    return style && !style->effects.empty();
  });
}

// The Image dirt source reads a plain still image here; every other source (live
// artwork, an FX output) is captured by bind_mask_sources for the current frame.
void bind_dirt_image(const EvalContext& eval, const Document& document, EvaluatedEffect& effect, LensFlareDirtMask& mask) {
  if (mask.source != LensFlareDirtSource::image) return;
  const auto* image = effect.lens_flare_dirt_image ? document.raster.find_image(*effect.lens_flare_dirt_image) : nullptr;
  if (effect.lens_flare_dirt_image && (!image || !plain_still_image(document, *image))) {
    mask.live_source = true;
    return;
  }
  if (image && eval.images) mask.image = eval.images(*image);
  if (!mask.image || !has_cpu_pixels(*mask.image)) {
    mask.image.reset();
    effect.warning = "Lens Flare Dirt Image needs an available image or live source";
  }
}

// Textured elements (LF-5) and textured ghosts (LF-7) drawing a document image: each
// enabled one with an image reference resolves it; one without available pixels draws
// its built-in Texture.
void bind_element_images(const EvalContext& eval, const Document& document, EvaluatedEffect& effect,
                         EvaluatedLensFlare& flare) {
  for (const auto& element : effect.lens_flare.elements) {
    if (!element.enabled || !lens_flare_uses_texture(element.kind) || !element.image) continue;
    const auto* image = document.raster.find_image(*element.image);
    std::shared_ptr<const ImagePixels> pixels;
    if (image && eval.images) pixels = eval.images(*image);
    if (!pixels || !has_cpu_pixels(*pixels)) {
      effect.warning = "Lens Flare Textured element needs an available image; drawing its Texture";
      continue;
    }
    flare.images.push_back({element.id, std::move(pixels)});
  }
}

// Field occluders: the FX's Field layers, sampled at the fixed occlusion pattern
// over the light's disc (never per pixel). Coverage is the stack's weighted value
// with a base of 1, so a Mask layer blocks the light by the Field's strength.
template <class Sampler>
LensFlareOcclusion sample_occlusion(const Sampler& sampler, AffineTransform artboard_to_owner, Point light, double radius) {
  LensFlareOcclusion occlusion;
  occlusion.radius = radius;
  for (std::size_t index = 0; index < kLensFlareOcclusionSamples; ++index) {
    const auto offset = lens_flare_occlusion_sample(index);
    const Point at{light.x + offset.x * radius, light.y + offset.y * radius};
    const auto sample = sampler.evaluate(1., transform_point(artboard_to_owner, at), 0, {}, {0, 1}, kLensFlareOcclusionTarget);
    const auto coverage = float(std::clamp(sample.weighted(), 0., 1.));
    occlusion.coverage[index] = coverage;
    occlusion.fields = occlusion.fields || coverage > 0;
  }
  return occlusion;
}

// Bright Spots (LF-4b): the Field occluders' coverage at the nodes of a map three nodes
// per analysis cell across the frame, which the GPU samples where it finds each light.
// The sampler reads owner-local points (`owner_inverse` maps world there); the frame is in
// artboard units, which `artboard_to_owner` maps there.
void field_coverage_map(const EvalContext& eval, const Document& document, const EffectEntry* intent,
                        AffineTransform owner_inverse, AffineTransform artboard_to_owner, LensFlareSpots& spots) {
  if (!intent || intent->fields.empty() || spots.grid.frame.empty()) return;
  const auto layers = field_layers_for_target(effect_field_layers(*intent), kLensFlareOcclusionTarget);
  if (layers.empty()) return;
  const auto sampler = prepare_field_stack_sampler(eval, document, owner_inverse, layers);
  if (!sampler) return;
  const auto& frame = spots.grid.frame;
  const std::int32_t columns = 3 * spots.grid.columns + 1;
  const std::int32_t rows = 3 * spots.grid.rows + 1;
  std::vector<float> map;
  map.reserve(std::size_t(columns) * std::size_t(rows));
  bool any = false;
  for (std::int32_t row = 0; row < rows; ++row)
    for (std::int32_t column = 0; column < columns; ++column) {
      const Point at{frame.x + frame.width * column / (columns - 1), frame.y + frame.height * row / (rows - 1)};
      const auto sample = sampler.evaluate(1., transform_point(artboard_to_owner, at), 0, {}, {0, 1}, kLensFlareOcclusionTarget);
      map.push_back(float(std::clamp(sample.weighted(), 0., 1.)));
      any = any || map.back() > 0;
    }
  if (!any) return;
  spots.fields = std::move(map);
  spots.field_columns = columns;
  spots.field_rows = rows;
}

// The report key of a Bright Spots render: the FX, the frame and the detection
// values, so the canvas and describe match a report with the frame they show.
std::uint64_t spot_report_key(const EvaluatedEffect& effect, double frame, const LensFlareSettings& settings) {
  std::uint64_t hash = 1469598103934665603ull;
  const auto add = [&](const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
  };
  const auto id = effect.effect.text();
  add(id.data(), id.size());
  for (const double value : {frame, settings.spot_threshold, settings.spot_spacing, settings.spot_stability,
                             settings.max_lights, settings.offset_x, settings.offset_y})
    add(&value, sizeof value);
  return hash;
}

// The occlusion of every light at `lights` (one for a single light); a light without
// Field occluders keeps an inactive occlusion of its radius. `lights` are artboard units.
void field_occlusion(const EvalContext& eval, const Document& document, const EffectEntry* intent,
                     AffineTransform owner_inverse, AffineTransform artboard_to_owner, std::span<const Point> lights,
                     std::span<LensFlareOcclusion* const> occlusions) {
  if (!intent || intent->fields.empty()) return;
  const auto layers = field_layers_for_target(effect_field_layers(*intent), kLensFlareOcclusionTarget);
  if (layers.empty()) return;
  const auto sampler = prepare_field_stack_sampler(eval, document, owner_inverse, layers);
  if (!sampler) return;
  for (std::size_t i = 0; i < lights.size(); ++i)
    *occlusions[i] = sample_occlusion(sampler, artboard_to_owner, lights[i], occlusions[i]->radius);
}
} // namespace

std::optional<Point> spatial_light_point(const Document& document, const ArtboardIntent& board, const Uuid& light) {
  if (!spatial_inherited(document, light)) return std::nullopt;
  const auto world = spatial_world(document, light);
  const auto camera = world ? output_camera_view(document, board) : std::nullopt;
  if (!camera) return std::nullopt;
  return project_spatial_view_point(*camera, world->map({}));
}

std::optional<Uuid> lens_flare_stack_dirt_stage(const std::vector<EvaluatedStyleProgram>& styles,
    const EvaluatedStyleProgram& style, const EvaluatedEffect& flare, const FxBranchSource& source,
    const std::optional<Uuid>& owner) {
  if (source.owner != owner) return std::nullopt;
  const auto holder = std::ranges::find(styles, source.definition, &EvaluatedStyleProgram::definition);
  if (holder == styles.end()) return std::nullopt;
  const auto stage = std::ranges::find(holder->effects, source.group, &EvaluatedEffect::effect);
  if (stage == holder->effects.end() || stage->group) return std::nullopt;
  // Style tags run in order, so everything in an earlier tag has finished.
  if (&*holder != &style) return &*holder < &style ? std::optional{source.group} : std::nullopt;
  auto top = std::ranges::find(style.effects, flare.effect, &EvaluatedEffect::effect);
  while (top != style.effects.end() && top->group)
    top = std::ranges::find(style.effects, *top->group, &EvaluatedEffect::effect);
  if (top == style.effects.end() || top <= stage) return std::nullopt;
  return source.group;
}

void bind_lens_flare_effects(const EvalContext& eval, const Document& document, std::vector<EvaluatedStyleProgram>& styles,
    AffineTransform owner_inverse, const ArtboardIntent* board, double fps) {
  const double seconds = fps > 0 ? eval.frame_of(document) / fps : 0.;
  // Flare data is in artboard units. The board's transform places them in world (the
  // export resets it to identity; the live canvas keeps it), so map through it.
  const std::optional<Rect> artboard = board ? std::optional<Rect>{Rect{0, 0, board->width, board->height}}
                                             : std::nullopt;
  const auto artboard_to_world = board ? affine_from(board->transform) : AffineTransform{};
  const auto world_to_artboard = inverse(artboard_to_world);
  const auto artboard_to_owner = compose(owner_inverse, artboard_to_world);
  for (auto& style : styles) for (auto& effect : style.effects) {
    if (effect.type != EffectType::lens_flare) continue;
    effect.lens_flare_render = {};
    if (effect.warning && effect.warning->starts_with("Lens Flare")) effect.warning.reset();
    if (!effect.enabled || !has_effect_opacity(effect) || !artboard || artboard->empty() || !world_to_artboard) continue;
    const auto& settings = effect.lens_flare;

    // The light: Position, or the Light Object's origin plus Offset.
    Point source{settings.position_x, settings.position_y};
    std::shared_ptr<const PopulationMembers> population;
    if (settings.source_mode == LensFlareSourceMode::object && effect.lens_flare_light && eval.population)
      population = eval.population(*effect.lens_flare_light);
    if (settings.source_mode == LensFlareSourceMode::object) {
      std::optional<AffineTransform> world;
      std::optional<Point> projected;
      if (effect.lens_flare_light) {
        world = document.world_matrix(*effect.lens_flare_light);
        // A 3D object (or one inside a 3D placement) is where the output camera draws its
        // origin: its 2D matrix ignores depth and the camera.
        projected = spatial_light_point(document, *board, *effect.lens_flare_light);
      }
      if (projected) {
        source = {projected->x + settings.offset_x, projected->y + settings.offset_y};
      } else if (world) {
        const auto anchor = transform_point(*world_to_artboard, transform_point(*world, {}));
        source = {anchor.x + settings.offset_x, anchor.y + settings.offset_y};
      } else {
        effect.warning = "Lens Flare Object mode needs a light object; using Position";
      }
    }
    const auto light = lens_flare_light_values(settings, seconds);
    const Point center{artboard->x + artboard->width * .5 + settings.center_offset_x,
                       artboard->y + artboard->height * .5 + settings.center_offset_y};

    auto flare = std::make_shared<EvaluatedLensFlare>();
    flare->frame = *artboard;
    flare->owner_frame = transformed_bounds(*artboard, artboard_to_owner);
    flare->artboard_to_owner = artboard_to_owner;
    flare->artboard_to_world = artboard_to_world;
    flare->light = source;
    flare->center = center;
    flare->fog_phase = settings.fog_evolution * seconds;
    if (settings.source_mode == LensFlareSourceMode::bright_spots) {
      // Bright Spots (LF-4b): every analysis cell as a candidate light; the canvas
      // Light handle sits at the frame centre plus Offset (it moves every light).
      flare->light = {artboard->x + artboard->width * .5 + settings.offset_x,
                      artboard->y + artboard->height * .5 + settings.offset_y};
      layout_lens_flare_spots(*flare, settings, seconds);
      flare->spots->key = spot_report_key(effect, eval.frame_of(document), settings);
      flare->dirt = lens_flare_dirt_mask(settings);
      if (flare->dirt.used) bind_dirt_image(eval, document, effect, flare->dirt);
      bind_element_images(eval, document, effect, *flare);
      if (!flare->instances.empty())
        field_coverage_map(eval, document, effect_intent(document, style, effect), owner_inverse, artboard_to_owner,
                           *flare->spots);
      effect.lens_flare_render.data = std::move(flare);
      continue;
    }
    if (population) {
      // One light per published member (LF-4a), each with its own Field occlusion.
      // Members are published in world units.
      auto members = population->members;
      for (auto& member : members) {
        member.position = transform_point(*world_to_artboard, member.position);
        member.position.x += settings.offset_x;
        member.position.y += settings.offset_y;
      }
      layout_lens_flare_population(*flare, settings, members, seconds);
      flare->population = population->kind;
      flare->dirt = lens_flare_dirt_mask(settings);
      if (flare->dirt.used) bind_dirt_image(eval, document, effect, flare->dirt);
      bind_element_images(eval, document, effect, *flare);
      if (!flare->instances.empty()) {
        std::vector<Point> positions;
        std::vector<LensFlareOcclusion*> occlusions;
        for (auto& member : flare->lights) {
          positions.push_back(member.position);
          occlusions.push_back(&member.occlusion);
        }
        field_occlusion(eval, document, effect_intent(document, style, effect), owner_inverse, artboard_to_owner,
                        positions, occlusions);
      }
      effect.lens_flare_render.data = std::move(flare);
      continue;
    }
    append_lens_flare_disc(*flare, light, core::lens_flare_hides_disc(settings.elements));
    for (auto element : settings.elements) {
      if (element.blades > 0 && element.blades < 3) element.blades = 3;
      append_lens_flare_member(*flare, settings, element, light);
    }
    flare->dirt = lens_flare_dirt_mask(settings);
    if (flare->dirt.used) bind_dirt_image(eval, document, effect, flare->dirt);
    bind_element_images(eval, document, effect, *flare);
    if (!flare->instances.empty()) {
      flare->occlusion.radius = lens_flare_occlusion_radius(light.source_size, light.size);
      LensFlareOcclusion* occlusion = &flare->occlusion;
      field_occlusion(eval, document, effect_intent(document, style, effect), owner_inverse, artboard_to_owner,
                      {&source, 1}, {&occlusion, 1});
    }
    effect.lens_flare_render.data = std::move(flare);
  }
}
} // namespace vecto::core
