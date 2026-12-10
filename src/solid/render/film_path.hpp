#pragma once
#include "transport.hpp"
#include "primary_contribution.hpp"

namespace vecto::solid {
// A camera sample: the premultiplied foreground and, for catcher films, the receiver's
// canvas terms and lighting estimates (scene.hpp ReceiverLighting).
struct FilmSample {Pixel color;ReceiverLighting receiver;DenoiserGuide guide;};
// Beauty films (no catcher) trace the camera path directly. Catcher films first walk
// the camera ray (coverage): a visible solid replays it as the foreground, with
// camera rays passing through catchers; otherwise the first covered catcher is the
// receiver, traced twice with physical participation from its hit: with eligible
// objects, then ordinary objects filtered out of the same BVH (the unshadowed baseline).
enum class FilmStage : unsigned {beauty,coverage,foreground,objects,baseline,done,
  primary_crossing,primary_surface,primary_objects,primary_baseline};
// Field order is a GPU storage contract (shading_kernel.cu moves only the segments a
// suspended path still needs): pixel and stage, the transport's segmented storage, then
// the primary walk's three segments in the order they come alive, then state only
// catcher films keep.
struct FilmPath {
  unsigned pixel{};
  FilmStage stage{FilmStage::done};
  TransportState transport{};
  // The camera sample and its walk: live until the sample completes.
  CameraRay primary{};
  unsigned coverage_segment{};
  unsigned arena_slot{}, contribution_count{}, receiver_count{};
  bool contribution_overflow{};
  // A catcher's with-objects transport met an object its baseline filters out. Until it
  // does, the baseline would repeat the same hits and samples (primary_path.hpp).
  bool receiver_blocked{};
  // The participant being shaded and the crossing query that continues behind it.
  PrimaryContribution contribution;
  RayQuery next_primary;
  // A receiver's two correlated estimates (primary and catcher films).
  CameraRay receiver_ray{};
  Hit receiver_hit{};
  PrimaryReceiverContribution primary_receiver;
  float filtered_distance{};
  // Catcher films: the coverage walk and the artwork planes the camera ray crossed, as
  // the canvas composites them: their premultiplied colour in front of and behind the
  // receiver, the transmittance left after them and the front transmittance at the receiver.
  float coverage_distance{};
  glm::vec3 front_color{},behind_color{};
  float transmittance{1},front{1};
  bool receiver{},shadows_on_transparent{};
  // Written at completion, and the query the queue already holds.
  FilmSample result{{},{},{{1,1,1},{0,0,0}}};
  RayQuery query{};
};
SOLID_DEVICE inline FilmPath begin_film_path(const RayCamera& camera,unsigned pixel,unsigned width,
    unsigned height,unsigned sample,PreviewOutput output) {
  FilmPath path;
  path.pixel=pixel;
  path.primary=camera_ray(camera,pixel%width,pixel/width,width,height,sample);
  path.coverage_segment=path.primary.samples.segment;
  path.transport=begin_transport(path.primary,kVisibilityCamera);
  path.query=path.transport.query;
  path.stage=output==PreviewOutput::beauty ? FilmStage::beauty : FilmStage::coverage;
  return path;
}
// One crossing of the coverage walk; true while the walk continues.
SOLID_DEVICE inline bool film_coverage_step(const TransportScene& scene,FilmPath& path,Hit hit) {
  hit.primary_sample=true;hit.artboard_x=path.primary.artboard_sample.x;hit.artboard_y=path.primary.artboard_sample.y;
  path.coverage_distance+=hit.distance;
  const auto& primary=path.primary;
  const auto direction=primary.direction;
  const auto& instance=scene.instances[hit.instance];
  const auto& material=scene.materials[instance.material];
  const auto footprint=(primary.width+path.coverage_distance*primary.spread)/
      glm::max(.01f,glm::abs(glm::dot(hit_normal(scene,hit),direction)));
  const auto position=v(path.query.origin)+hit.distance*direction;
  // The same coverage addresses as the transport's camera segment (one per crossing).
  auto samples=primary.samples;samples.segment=path.coverage_segment++;
  if (instance.light_index!=~0u) {
    // Area lights are invisible to camera rays (transport_step.hpp).
  } else if (material.holdout) {
    // Artwork the canvas draws: in front of the receiver it hides the shadow, behind
    // it the shadow darkens it (see catcher_composite.hpp).
    const auto artwork=artwork_color(scene,hit,footprint);
    const auto alpha=glm::clamp(artwork.w,0.f,1.f);
    (path.receiver ? path.behind_color : path.front_color)+=path.transmittance*glm::vec3(artwork);
    path.transmittance*=1-alpha;
  } else {
    const auto opacity=hit_coverage(scene,hit,direction,footprint);
    if (instance.shadow_catcher) {
      if (!path.receiver && samples.covered(opacity)) {
        path.receiver=true;path.shadows_on_transparent=instance.shadows_on_transparent;path.front=path.transmittance;
        path.receiver_hit=hit;path.receiver_hit.distance=0;
        path.receiver_ray={samples,primary.spread,primary.width+path.coverage_distance*primary.spread,1e30f,primary.artboard_sample,position,direction};
        // Light Path Ray Length: the replayed camera ray already travelled to the receiver
        // from the last surface it crossed, as the walk and the transport measure it.
        path.receiver_ray.artboard_sample.z=hit.distance;
      }
    } else if (samples.covered(opacity)) {
      // A solid is visible: replay the camera ray, passing through receivers.
      path.transport=begin_transport(primary,kVisibilityCamera,true);
      path.query=path.transport.query;path.stage=FilmStage::foreground;return true;
    }
  }
  // Nothing beyond opaque artwork shows on the canvas.
  if (!(path.transmittance>1e-3f)) return false;
  path.query.limit-=hit.distance+1e-4f;
  path.query.origin=pod(position+direction*1e-4f);
  return path.query.limit>0;
}
// Ends the coverage walk at the receiver: its canvas terms, then the receiver's
// lighting with every object. False when the canvas shows nothing it could darken.
SOLID_DEVICE inline bool begin_receiver(FilmPath& path,Hit& hit) {
  if (!path.receiver || !(path.front>1e-3f)) return false;
  // What the canvas shows through the receiver: artwork behind it (as composited)
  // and the remaining transparency, which the shadow covers only when Shadows on
  // Transparent Areas is on. Added light needs something to land on likewise.
  const bool transparent=path.shadows_on_transparent;
  const auto clear=transparent ? path.transmittance : 0.f;
  const auto weight=transparent ? path.front : path.front-path.transmittance;
  if (!(weight>1e-6f)) return false;
  auto& receiver=path.result.receiver;
  receiver.weight=weight;
  receiver.shaded=pod(path.behind_color+clear);
  if (transparent) { receiver.canvas=pod(path.front_color+path.behind_color+clear);receiver.alpha=1; }
  path.transport=begin_transport(path.receiver_ray,kVisibilityPhysical);
  path.stage=FilmStage::objects;hit=path.receiver_hit;
  return true;
}
// Resume after exactly one traversal; false once the sample is complete.
// Camera coverage and both correlated receiver estimates suspend at traversal
// boundaries too. The baseline filters the same BVH, never a second scene.
SOLID_DEVICE inline bool advance_film_path(const TransportScene& scene,FilmPath& path,Hit hit) {
  for (;;) {
    if (path.stage==FilmStage::coverage) {
      // True while walking, and once the walk hands over to the foreground.
      if (hit.triangle!=~0u && film_coverage_step(scene,path,hit)) return true;
      if (!begin_receiver(path,hit)) {path.stage=FilmStage::done;return false;}
    }
    if (path.stage==FilmStage::baseline && hit.triangle!=~0u) {
      const auto& instance=scene.instances[hit.instance];
      if (!instance.shadow_catcher && maximum(v(scene.materials[instance.material].emission))<=0) {
        const auto step=hit.distance+1e-4f;
        path.filtered_distance+=step;path.query.limit-=step;
        if (path.query.limit>0) {
          path.query.origin=pod(v(path.query.origin)+v(path.query.direction)*step);return true;
        }
        hit={};
      } else hit.distance+=path.filtered_distance;
    }
    path.filtered_distance=0;
    if (advance_transport(scene,path.transport,hit)) {path.query=path.transport.query;return true;}
    if (path.stage==FilmStage::beauty || path.stage==FilmStage::foreground) {
      // A solid behind a receiver but hidden by opaque artwork in between: the
      // receiver darkens that artwork instead.
      if (path.stage==FilmStage::foreground && !path.transport.covered && begin_receiver(path,hit)) continue;
      path.result.color=transport_sample(path.transport);
      path.result.guide=path.transport.guide;path.stage=FilmStage::done;return false;
    }
    const auto color=path.transport.result*path.transport.ao*path.result.receiver.weight;
    if (path.stage==FilmStage::objects) {
      path.result.receiver.with_objects=pod(color);path.result.guide=path.transport.guide;
      path.transport=begin_transport(path.receiver_ray,kVisibilityPhysical);
      path.query=path.transport.query;path.stage=FilmStage::baseline;hit=path.receiver_hit;
      continue;
    }
    path.result.receiver.baseline=pod(color);path.stage=FilmStage::done;return false;
  }
}
template<class Intersector>
SOLID_DEVICE FilmSample trace_film(const TransportScene& scene,const RayCamera& camera,unsigned x,unsigned y,
    unsigned width,unsigned height,unsigned sample,PreviewOutput output,Intersector intersect) {
  auto path=begin_film_path(camera,y*width+x,width,height,sample,output);
  while (advance_film_path(scene,path,intersect(path.query))) {}
  return path.result;
}
}
