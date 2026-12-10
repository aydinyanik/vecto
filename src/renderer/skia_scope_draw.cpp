#include "particles_3d_draw.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "skia_scope_draw.hpp"
#include "skia_layer_3d_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_depth_of_field.hpp"
#include "skia_camera_lens.hpp"
#include "vecto/core/camera_lens.hpp"
#include "skia_blend_mode.hpp"
#include "skia_shape_clip.hpp"
#include "skia_adapter_conversions.hpp"
#include "retained_scope_identities.hpp"
#include "skia_pattern_draw.hpp"
#include "skia_seamless_artboard.hpp"
#include "skia_spectral_scope.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include <algorithm>
#include <unordered_set>
#include <limits>
#include <map>
#include <tuple>
#include <unordered_map>
#include "skia_artwork_antialias.hpp"
#include "skia_pixel_snap_draw.hpp"
namespace vecto::renderer {
namespace {
bool particle_scope(const core::EvaluatedScene& scene,std::size_t scope) {
  if(!scene.layers_3d)return false;
  const auto contains=[&](const auto& program) {
    for(std::size_t i=0;i<program.size();++i) {
      const auto& command=program[i];
      if(command.operation!=core::Layer3DPaintOperation::enter_scope || command.index!=scope)continue;
      for(auto child=i+1;child<std::min<std::size_t>(command.matching,program.size());++child)
        if(program[child].operation==core::Layer3DPaintOperation::draw_particles)return true;
    }
    return false;
  };
  if(contains(scene.layers_3d->outer_program))return true;
  return std::ranges::any_of(scene.layers_3d->layers,[&](const auto& layer){return contains(layer.body_program);});
}
bool uses_sdf_blend(const std::vector<core::EvaluatedStyleProgram>& filters) {
  return std::ranges::any_of(filters, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& effect) {
      return effect.enabled && effect.type == core::EffectType::sdf_blend;
    });
  });
}
// A nested scope that changes how its contents composite is drawn as one object;
// plain pass-through grouping is looked through.
bool composited_scope(const core::EvaluatedPaintScope& scope) {
  return scope.filter_layer || !scope.filters.empty() || scope.opacity != 1 ||
      scope.blend_mode != core::BlendMode::pass_through || scope.clip || scope.shape_clip ||
      scope.pattern || scope.particle_clip_projection || scope.depth_ordered_card;
}
// Splits a scope into the logical objects SDF Blend unions, grouped like the SDF
// Blend modifier: parts of one object share a source, while Cloner occurrences
// stay separate. The ranges borrow `draw_range` for this synchronous draw.
detail::EffectScopeSources scope_sources(const core::EvaluatedScene& scene,
    std::size_t scope_index, const ScopeRangeDraw& draw_range) {
  using Key = std::tuple<int, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;
  const auto& scope = scene.paint_scopes[scope_index];
  std::map<Key, std::size_t> found;
  std::vector<std::vector<std::pair<std::size_t, std::size_t>>> ranges;
  detail::EffectScopeSources result;
  const auto add = [&](Key key, std::size_t begin, std::size_t end, core::Rect bounds) {
    const auto [at, inserted] = found.try_emplace(key, ranges.size());
    if (inserted) { ranges.emplace_back(); result.bounds.push_back(bounds); }
    else result.bounds[at->second] = core::united(result.bounds[at->second], bounds);
    ranges[at->second].emplace_back(begin, end);
  };
  std::size_t child = scope_index + 1;
  for (std::size_t index = scope.begin; index < scope.end;) {
    while (child < scene.paint_scopes.size() && scene.paint_scopes[child].begin < index) ++child;
    std::size_t nested = child;
    while (nested < scene.paint_scopes.size() && scene.paint_scopes[nested].begin == index &&
           (scene.paint_scopes[nested].end > scope.end || !composited_scope(scene.paint_scopes[nested]))) ++nested;
    if (nested < scene.paint_scopes.size() && scene.paint_scopes[nested].begin == index) {
      const auto& unit = scene.paint_scopes[nested];
      add({0, std::uint32_t(nested), 0, 0, 0}, index, unit.end, unit.visual_bounds);
      index = unit.end;
      continue;
    }
    const auto& item = scene.items[index];
    if (item.continuous_blend_owner)
      add({1, item.continuous_blend_owner->handle(), 0, 0, 0}, index, index + 1, item.visual_bounds);
    else
      add({item.generated_instance ? 3 : 2, item.owner.handle(), item.source.handle(),
           item.generated_instance ? item.instance_index : 0,
           item.generated_instance ? item.instance_source_index : 0}, index, index + 1, item.visual_bounds);
    ++index;
  }
  result.draw = [ranges = std::move(ranges), &draw_range](SkCanvas& canvas, std::size_t source) {
    for (const auto& [begin, end] : ranges[source]) draw_range(canvas, begin, end);
  };
  return result;
}
}
void apply_paint_scope_clip(SkCanvas& destination,const core::EvaluatedPaintScope& scope,SceneDrawMetrics& metrics) {
  // The prototype mask belongs to the particle's source plane. Clip
  // under that plane's projection, then restore only the matrix so the
  // isolated children keep their ordinary projected draw transforms.
  const auto clip_matrix = destination.getLocalToDevice();
  if (scope.particle_clip_projection) {
    const auto& h = scope.particle_clip_projection->coefficients;
    destination.concat(SkMatrix::MakeAll(h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8]));
  }
  if (scope.clip) {
    const auto r = *scope.clip; SkPathBuilder clip; bool first = true;
    for (const auto p : {core::Point{r.x,r.y}, core::Point{r.x+r.width,r.y},
                         core::Point{r.x+r.width,r.y+r.height}, core::Point{r.x,r.y+r.height}}) {
      const auto q = core::transform_point(scope.clip_to_world, p);
      if (first) clip.moveTo(q.x,q.y); else clip.lineTo(q.x,q.y);
      first = false;
    }
    clip.close(); destination.clipPath(clip.detach(), artwork_antialias());
  }
  detail::apply_shape_clip(destination, scope.shape_clip, scope.clip_to_world, metrics);
  if (scope.particle_clip_projection) destination.setMatrix(clip_matrix);
}
void draw_paint_scope(SkCanvas& destination, const core::EvaluatedScene& scene,
    std::size_t scope_index, SceneDrawMetrics& metrics, const SceneDrawOverrides* overrides,
    const ScopeInputDraw& outer_input, const ScopeRangeDraw& draw_range) {
  const auto& scope=scene.paint_scopes.at(scope_index);
  // Pixel Snap (OUTPUT-005): a scope whose items share one offset moves whole.
  const PixelSnapScopeShift pixel_snap_shift(destination, scene, scope.begin, scope.end);
  // Linear Blend Math: the contents blend in linear channels; the scope itself
  // composites in the outer space.
  const ScopeInputDraw linear_input=[&](SkCanvas& canvas) {
    const core::BlendModeSpaceScope space(core::BlendModeSpace::linear);
    outer_input(canvas);
  };
  const auto& draw_input=scope.linear_blend ? linear_input : outer_input;
  // A Pattern draws its range only as the repeated tile.
  if (scope.pattern) { draw_pattern_scope(destination, scope.pattern, metrics); return; }
  auto input_bounds=scope.input_bounds, visual_bounds=scope.visual_bounds;
  if (scene.layers_3d && overrides && overrides->layers_3d) {
    const auto& program=scene.layers_3d->outer_program;
    for (std::size_t at=0;at<program.size();++at) {
      if (program[at].operation!=core::Layer3DPaintOperation::enter_scope || program[at].index!=scope_index) continue;
      for (auto child=at+1;child<program[at].matching;++child)
        if (program[child].operation==core::Layer3DPaintOperation::draw_layer) {
          const auto& layer=scene.layers_3d->layers.at(program[child].index);
          if (const auto* body=overrides->layers_3d->find(layer.key);body && body->state==Layer3DBodyState::ready) {
            input_bounds=core::united(input_bounds,body->world);visual_bounds=core::united(visual_bounds,body->world);
          }
        }
      break;
    }
  }
if (scope.filter_layer) {
  core::DrawItem input;
  input.owner = input.source = scope.owner;
  input.local_bounds = input_bounds;
  input.visual_bounds = visual_bounds;
  input.style_program = scope.filters;
  input.reached_artwork_input = scope.reaches_artwork;
  // An unchanged FX layer keeps its identity across scenes, so its
  // raster survives edits elsewhere (retained composites).
  const auto identity = overrides && overrides->scopes
      ? overrides->scopes->identity(scene, scope_index) : scene.paint_identity;
  const bool blends = draw_range && uses_sdf_blend(scope.filters);
  auto sources = blends ? scope_sources(scene, scope_index, draw_range) : detail::EffectScopeSources{};
  sources.spectral_boundary = spectral_scope_boundary(scene, scope_index);
  if (!detail::draw_live_effect_item(destination, input, scene.quality,
                                     metrics, false, draw_input,
                                      identity, scope_index, particle_scope(scene,scope_index), blends || sources.spectral_boundary ? &sources : nullptr))
    draw_input(destination);
} else {
  SkPaint composite;
  composite.setAlphaf(static_cast<float>(scope.opacity));
  detail::apply_blend_mode(composite,
      scope.blend_mode == core::BlendMode::pass_through
          ? core::BlendMode::normal : scope.blend_mode);
  if (scope.opacity == 1 && scope.blend_mode == core::BlendMode::pass_through)
    destination.save();
  else {
    const auto& b = visual_bounds;
    const auto tight = SkRect::MakeXYWH(static_cast<float>(b.x),
        static_cast<float>(b.y), static_cast<float>(b.width), static_cast<float>(b.height));
    destination.saveLayer(&tight, &composite);
  }
  apply_paint_scope_clip(destination,scope,metrics);
  draw_input(destination);
  destination.restore();
}
}
void draw_ordered_scopes(SkCanvas& canvas, const core::EvaluatedScene& scene,
    const core::EvaluatedArtboard& board, core::AffineTransform board_inverse,
    const core::CanvasProjection& projection, double device_scale, SceneDrawMetrics& metrics,
    const SceneDrawOverrides* overrides, bool allow_halftone_batch, const ScopeItemDraw& draw_item_on) {
// Render the laminar paint-scope program in world space. Offscreens receive
// complete input ranges even when the retained destination has a damage clip.
canvas.save();
canvas.concat(detail::sk_matrix(board_inverse));
std::unordered_map<std::size_t, const core::EvaluatedPaintScope*> card_composites;
for (const auto& scope : scene.paint_scopes)
  if (scope.depth_ordered_card) card_composites.emplace(scope.begin, &scope);
// Imported meshes never use the old image-card fallback while their shared
// native layer is preparing. Ordinary artwork retains its existing preview path.
std::unordered_set<std::size_t> native_gltf;
if (scene.layers_3d) for (const auto& layer:scene.layers_3d->layers)
  for (const auto& participant:layer.participants)
    if (participant.id.kind==core::Layer3DParticipantKind::gltf_mesh)
      native_gltf.insert(participant.items.begin(),participant.items.end());
std::function<void(SkCanvas&, std::size_t, std::size_t, std::size_t)> render_range;
render_range = [&](SkCanvas& destination, std::size_t begin, std::size_t end,
                   std::size_t scope_start) {
  std::size_t index = begin;
  std::size_t scope_index = scope_start;
  while (index < end) {
    if (native_gltf.contains(index)) {++index;continue;}
    while (scope_index < scene.paint_scopes.size() &&
           (scene.paint_scopes[scope_index].begin < index ||
            scene.paint_scopes[scope_index].depth_ordered_card)) ++scope_index;
    if (scope_index < scene.paint_scopes.size()) {
      const auto& scope = scene.paint_scopes[scope_index];
      if (scope.begin == index && scope.end <= end) {
        const auto child_scope = scope_index + 1;
        const auto draw_input = [&](SkCanvas& input) {
          render_range(input, scope.begin, scope.end, child_scope);
        };
        const auto draw_range = [&](SkCanvas& input, std::size_t first, std::size_t last) {
          render_range(input, first, last, child_scope);
        };
        draw_paint_scope(destination, scene, scope_index, metrics, overrides, draw_input, draw_range);
        index = scope.end;
        ++scope_index;
        continue;
      }
    }
    const auto& item = scene.items[index];
    if (item.spatial_card && item.artboard_owner == board.id) {
      auto run = std::ranges::lower_bound(scene.spatial_runs, index, {}, &core::SpatialRun::begin);
      if ((run==scene.spatial_runs.end() || run->begin>index) && run!=scene.spatial_runs.begin() && std::prev(run)->end>index) --run;
      if (run != scene.spatial_runs.end() && run->begin<=index && run->end>index) {
        // Camera depth of field renders and prefilters each card once per run; its
        // depth fragments share that result and release it after their last piece.
        std::unordered_map<std::size_t, std::size_t> pieces;
        std::unordered_map<std::size_t, std::shared_ptr<const detail::DepthOfFieldCard>> blurred;
        const auto count_pieces = [&] {
          pieces.clear();
          for (const auto& fragment : run->fragments)
            if (fragment.item>=index && fragment.item<end && scene.items[fragment.item].spatial_card->depth_of_field) ++pieces[fragment.item];
        };
        count_pieces();
        // `composite`: apply the card's opacity/blending here (else the caller does). Depth of field:
        // `shared` prepares a card once on this canvas for its pieces (released after the last one),
        // `isolated` prepares it for this piece's own layer, `placed` uses the one the caller prepared.
        enum class Blur { shared, isolated, placed };
        const auto draw_fragment = [&](SkCanvas& canvas, const core::SpatialFragment& fragment, bool composite, Blur blur) {
          const auto& card_item = scene.items[fragment.item];
          // Apply object opacity/blending after depth ordering, to the complete
          // card appearance. RAII also restores this layer on the DOF fast path.
          SkAutoCanvasRestore composite_restore(&canvas, false);
          if (const auto found = card_composites.find(fragment.item); composite && found != card_composites.end()) {
            const auto& scope = *found->second;
            SkPaint paint;
            paint.setAlphaf(static_cast<float>(scope.opacity));
            detail::apply_blend_mode(paint, scope.blend_mode);
            const auto& b = scope.visual_bounds;
            const auto tight = SkRect::MakeXYWH(static_cast<float>(b.x), static_cast<float>(b.y),
                static_cast<float>(b.width), static_cast<float>(b.height));
            canvas.save();
            canvas.clipRect(tight);
            canvas.saveLayer(&tight, &paint);
          }
          const auto draw_card = [&](SkCanvas& card_canvas, const core::DrawItem& input) {
            const auto& h = card_item.spatial_card->source_world_to_output_world.coefficients;
            card_canvas.concat(SkMatrix::MakeAll(h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8]));
            draw_item_on(card_canvas, input, {});
          };
          if (const auto count = pieces.find(fragment.item); count != pieces.end()) {
            // Seam topology stays fixed while the remaining-piece count falls.
            // The final piece must not replay the complete card over earlier ones.
            const bool split = std::ranges::any_of(fragment.outer_edges,
                [](bool outer) { return !outer; });
            std::shared_ptr<const detail::DepthOfFieldCard> prepared;
            if (blur == Blur::isolated) prepared = detail::prepare_depth_of_field(canvas, card_item, scene.quality, draw_card, metrics);
            else if (blur == Blur::placed) { if (const auto found = blurred.find(fragment.item); found != blurred.end()) prepared = found->second; }
            else {
              auto found = blurred.find(fragment.item);
              if (found == blurred.end())
                found = blurred.emplace(fragment.item, detail::prepare_depth_of_field(
                    canvas, card_item, scene.quality, draw_card, metrics)).first;
              prepared = found->second;
              if (--count->second == 0) blurred.erase(found);
            }
            if (prepared) {
              detail::draw_depth_of_field(canvas, *prepared, fragment, split, metrics);
              return;
            }
          }
          canvas.save();
          SkPathBuilder clip;
          for (std::size_t p=0; p<fragment.polygon.size(); ++p) {
            const auto point=fragment.polygon[p];
            if (p) clip.lineTo(point.x,point.y); else clip.moveTo(point.x,point.y);
          }
          clip.close(); canvas.clipPath(clip.detach(), false);
          draw_card(canvas, card_item);
          canvas.restore();
        };
        const auto in_range = [&](const core::SpatialFragment& fragment) { return fragment.item>=index && fragment.item<end; };
        // The ideal image of a fragment: its polygon (output world) widened by the depth-of-field halo
        // and antialiasing (a card's own bounds may still be its source bounds here).
        const auto fragment_ideal_bounds = [&](const core::SpatialFragment& fragment) {
          double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left;
          for (const auto point : fragment.polygon) {
            left = std::min(left, point.x); right = std::max(right, point.x); top = std::min(top, point.y); bottom = std::max(bottom, point.y);
          }
          if (!(right >= left) || !(bottom >= top)) return core::Rect{};
          const auto& dof = scene.items[fragment.item].spatial_card->depth_of_field;
          const double margin = 2 + (dof ? 3 * core::kDepthOfFieldSigma * dof->maximum : 0);
          return core::Rect{left - margin, top - margin, right - left + 2 * margin, bottom - top + 2 * margin};
        };
        const auto lens_of = [&](const core::SpatialFragment& fragment) { return scene.items[fragment.item].spatial_card->lens.get(); };
        // TRACK-004: a camera with lens distortion. One ideal-domain layer per run, redistorted once,
        // when every card shares the lens and composites source-over (src-over associates, so the
        // layer equals drawing the cards directly); otherwise each fragment gets its own layer and is
        // composited with its card's blending over the plate.
        const core::SpatialLens* shared{};
        bool uniform = true, first = true;
        core::Rect ideal_bounds{};
        for (const auto& fragment : run->fragments) {
          if (!in_range(fragment)) continue;
          const auto* lens = lens_of(fragment);
          if (first) { shared = lens; first = false; }
          if (lens != shared && !(lens && shared && lens->lens == shared->lens)) uniform = false;
          if (const auto found = card_composites.find(fragment.item); found != card_composites.end() &&
              found->second->blend_mode != core::BlendMode::normal && found->second->blend_mode != core::BlendMode::pass_through) uniform = false;
          const auto bounds = fragment_ideal_bounds(fragment);
          ideal_bounds = ideal_bounds.empty() ? bounds : core::united(ideal_bounds, bounds);
        }
        // A piece the canvas cannot carry the lens for is drawn at its ideal position, by itself and
        // counted (review M2: never the whole run silently).
        const auto fragment_through_lens = [&](const core::SpatialFragment& fragment, const core::SpatialLens& lens) {
          SkPaint paint;
          if (const auto found = card_composites.find(fragment.item); found != card_composites.end()) {
            paint.setAlphaf(static_cast<float>(found->second->opacity));
            detail::apply_blend_mode(paint, found->second->blend_mode);
          }
          const auto& card_item = scene.items[fragment.item];
          // Depth of field once per card (review m2): prepared for the device region every lens layer of
          // the card samples, then placed in each fragment's layer.
          if (card_item.spatial_card->depth_of_field && pieces.contains(fragment.item) && !blurred.contains(fragment.item)) {
            core::Rect card_bounds{};
            for (const auto& other : run->fragments)
              if (other.item == fragment.item) card_bounds = card_bounds.empty() ? fragment_ideal_bounds(other) : core::united(card_bounds, fragment_ideal_bounds(other));
            if (const auto region = detail::camera_lens_source(destination, lens, card_bounds)) {
              const auto draw_card = [&](SkCanvas& card_canvas, const core::DrawItem& input) {
                const auto& h = card_item.spatial_card->source_world_to_output_world.coefficients;
                card_canvas.concat(SkMatrix::MakeAll(h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8]));
                draw_item_on(card_canvas, input, {});
              };
              blurred.emplace(fragment.item, detail::prepare_depth_of_field(destination, card_item, scene.quality, draw_card, metrics, &*region));
            }
          }
          const bool shared_blur = blurred.contains(fragment.item);
          if (!detail::draw_through_camera_lens(destination, lens, fragment_ideal_bounds(fragment), scene.quality, &paint,
                  [&](SkCanvas& canvas) { draw_fragment(canvas, fragment, false, shared_blur ? Blur::placed : Blur::isolated); }, metrics)) {
            ++metrics.camera_lens_fallbacks;
            draw_fragment(destination, fragment, true, Blur::shared);
          } else if (shared_blur) {
            if (auto count = pieces.find(fragment.item); count != pieces.end() && --count->second == 0) blurred.erase(fragment.item);
          }
        };
        bool drawn = false;
        if (shared && uniform) {
          // Every level of the layer replays the run, each with its own depth-of-field preparation.
          const auto draw_run = [&](SkCanvas& canvas) {
            count_pieces(); blurred.clear();
            for (const auto& fragment : run->fragments) if (in_range(fragment)) draw_fragment(canvas, fragment, true, Blur::shared);
          };
          drawn = detail::draw_through_camera_lens(destination, *shared, ideal_bounds, scene.quality, nullptr, draw_run, metrics);
          count_pieces(); blurred.clear();
        }
        if (!drawn)
          for (const auto& fragment : run->fragments) {
            if (!in_range(fragment)) continue;
            if (const auto* lens = lens_of(fragment)) fragment_through_lens(fragment, *lens);
            else draw_fragment(destination, fragment, true, Blur::shared);
          }
        index=std::min(run->end,end);
        continue;
      }
      ++index; continue; // Clipped/singular cards never fall back to unprojected paint.
    }
    if (item.artboard_owner == board.id && item.continuous_blend_owner) {
      std::size_t last = index + 1;
      while (last < end && scene.items[last].continuous_blend_owner == item.continuous_blend_owner &&
             (scope_index == scene.paint_scopes.size() || scene.paint_scopes[scope_index].begin >= last + 1)) ++last;
      if (last - index > 1) {
        const std::span<const core::DrawItem> samples{scene.items.data() + index, last - index};
        draw_item_on(destination, samples.front(), {});
        // Batched draws bypass the per-item path that draws a seamless board's copies.
        if (!detail::seamless_artboard_active() && detail::draw_smooth_blend_mesh(destination, samples, {}, projection,
                                          device_scale, scene.quality, metrics)) {
          draw_item_on(destination, samples.back(), {});
        } else {
          for (std::size_t sample = 1; sample < samples.size(); ++sample)
            draw_item_on(destination, samples[sample], {});
        }
        index = last;
        continue;
      }
    }
    if (item.artboard_owner == board.id) {
      const auto boundary = scope_index < scene.paint_scopes.size()
          ? std::min(end, scene.paint_scopes[scope_index].begin) : end;
      if (allow_halftone_batch && !detail::seamless_artboard_active() && boundary > index) {
        if (const auto count = detail::draw_halftone_batch(destination,
                std::span<const core::DrawItem>{scene.items}.subspan(index, boundary-index),
                {}, metrics)) {
          index += count;
          continue;
        }
      }
      draw_item_on(destination, item, {});
    }
    ++index;
  }
};
if (scene.layers_3d) {
  using Op=core::Layer3DPaintOperation;
  std::function<void(SkCanvas&,const std::vector<core::Layer3DPaintCommand>&,
      std::size_t,std::size_t,const core::Layer3DScope*)> program;
  program=[&](SkCanvas& destination,const auto& commands,std::size_t begin,std::size_t end,
      const core::Layer3DScope* layer) {
    for (auto at=begin;at<end;++at) {
      const auto& command=commands[at];
      if (command.operation==Op::enter_scope) {
        draw_paint_scope(destination,scene,command.index,metrics,overrides,[&](SkCanvas& input) {
          program(input,commands,at+1,command.matching,layer);
        });
        at=command.matching;
      } else if (command.operation==Op::draw_particles) {
        if (command.particles && command.particles->artboard==board.id &&
            !draw_particles_3d(destination,command.particles,metrics,scene.quality==core::EvaluationQuality::final))
          ++metrics.effect_surface_failures;
      } else if (command.operation==Op::draw_item) {
        auto last=command.index+1;
        while (at+1<end && commands[at+1].operation==Op::draw_item && commands[at+1].index==last) { ++at; ++last; }
        render_range(destination,command.index,last,scene.paint_scopes.size());
      } else if (command.operation==Op::draw_layer) {
        const auto& body=scene.layers_3d->layers.at(command.index);
        if (body.key.artboard!=board.id) continue;
        const auto* prepared=overrides && overrides->layers_3d &&
            overrides->source_raster_layer!=body.key ? overrides->layers_3d->find(body.key) : nullptr;
        if (prepared && prepared->state==Layer3DBodyState::ready && prepared->image) {
          draw_layer_3d_body(destination,*prepared);
          // Another scene's body (an earlier frame, or the simulation before an edit) stands in
          // until this scene's is complete: the frame is provisional, so no cache keeps it.
          if (!overrides->layers_3d->current_for(scene.generation)) ++metrics.provisional_effect_stages;
        }
        else program(destination,body.body_program,0,body.body_program.size(),&body);
      } else if (command.operation==Op::replace_region && layer) {
        // Until the 3D renderer publishes this layer's body, its regions show their flat
        // items. A parametric 3D primitive's flat item is only its bounding card, so it
        // shows nothing instead of a card that the 3D shape replaces moments later.
        const auto flat=[&](std::size_t item) { return !scene.items[item].parametric_3d; };
        const auto& items=layer->regions.at(command.index).original_items;
        for (std::size_t n=0;n<items.size();) {
          if (!flat(items[n])) {
            ++n;
            continue;
          }
          const auto first=items[n];auto last=first+1;
          while (++n<items.size() && items[n]==last && flat(items[n])) ++last;
          render_range(destination,first,last,scene.paint_scopes.size());
        }
      }
    }
  };
  program(canvas,scene.layers_3d->outer_program,0,scene.layers_3d->outer_program.size(),nullptr);
  canvas.restore();
  return;
}
// Board filtering never captures another artboard's items or backdrop.
for (std::size_t begin = 0; begin < scene.items.size();) {
  if (scene.items[begin].artboard_owner != board.id) { ++begin; continue; }
  std::size_t end = begin + 1;
  while (end < scene.items.size() && scene.items[end].artboard_owner == board.id) ++end;
  render_range(canvas, begin, end, 0);
  begin = end;
}
canvas.restore();

}
}
