#pragma once
#include "film_path.hpp"
#include "primary_resolve.hpp"

namespace vecto::solid {
struct PrimaryArenaView final {
  PrimaryContribution* records{};
  PrimaryReceiverContribution* receivers{};
  unsigned capacity{}, region{~0u};
  std::uint64_t prefix_revision{};
};
SOLID_DEVICE inline void emit_primary(FilmPath& path,PrimaryArenaView arena) {
  if (path.contribution_count==arena.capacity) {path.contribution_overflow=true;path.stage=FilmStage::done;return;}
  arena.records[path.contribution_count++]=path.contribution;
  path.next_primary.primary_count=path.contribution_count;
  path.query=path.next_primary;path.stage=FilmStage::primary_crossing;
}
// A primary crossing is an operation. Scattered and receiver rays still query
// every physical participant in the shared scene, without a primary-region mask.
SOLID_DEVICE inline bool advance_primary_path(const TransportScene& scene,FilmPath& path,Hit hit,PrimaryArenaView arena) {
  for (;;) {
    if (path.stage==FilmStage::primary_crossing) {
      hit.primary_sample=true;hit.artboard_x=path.primary.artboard_sample.x;hit.artboard_y=path.primary.artboard_sample.y;
      if (primary_walk_ends(path.query,hit)) {path.stage=FilmStage::done;return false;}

      const auto& instance=scene.instances[hit.instance];
      const auto position=v(path.query.origin)+hit.distance*v(path.query.direction);
      path.coverage_distance=glm::length(position-path.primary.origin);
      path.next_primary=path.query;
      bool seen=false;
      for (unsigned i=0;i<path.contribution_count;++i)
        if (arena.records[i].participant==instance.participant) {seen=true;break;}
      if (instance.primary_region!=arena.region || instance.participant==~0u || instance.light_index!=~0u || seen) {
        path.query=path.next_primary;return true;
      }
      auto samples=path.primary.samples;
      samples.segment=instance.primary_seed ? instance.primary_seed : instance.participant+1;
      if(scene.materials[instance.material].gltf)samples.segment+=path.coverage_segment;
      path.contribution={};
      auto& record=path.contribution;
      record.pixel=path.pixel;record.sample=samples.index;
      record.camera_depth=path.coverage_distance;record.participant=instance.participant;record.paint_tie=instance.paint_tie;
      record.opacity=instance.primary_opacity;record.blend=instance.primary_blend;
      const auto footprint=(path.primary.width+path.coverage_distance*path.primary.spread)/
          glm::max(.01f,glm::abs(glm::dot(hit_normal(scene,hit),path.primary.direction)));
      const auto& material=scene.materials[instance.material];
      if (material.holdout) {
        const auto pixel=artwork_color(scene,hit,footprint);
        record.opacity=1; // artwork_color includes the card's continuous object opacity.
        record.operation=PrimaryOperation::artwork;record.radiance={pixel.r,pixel.g,pixel.b,pixel.a};
        emit_primary(path,arena);return !path.contribution_overflow;
      }
      // Light Path: the camera ray from the camera, as the transport that shades it reports it.
      ProgramRay camera;camera.travelled=path.coverage_distance-hit.distance;
      if (!samples.covered(hit_coverage(scene,hit,path.primary.direction,footprint,camera))) {
        if(material.gltf || instance.participant_shared) {
          // A source cutout/backface is not a completed participant: a farther
          // triangle of the same imported mesh may still provide its coverage.
          // Neither is a see-through instance among several of one participant (object
          // particles): the ones behind it still show. Its own seed decides its coverage, so
          // its farther surfaces miss like this one, as a separate object's would.
          path.query.origin=pod(position+path.primary.direction*1e-4f);
          path.query.limit-=hit.distance+1e-4f;
          if(material.gltf)++path.coverage_segment;
          return true;
        }
        emit_primary(path,arena);return !path.contribution_overflow;
      }
      path.receiver_ray={samples,path.primary.spread,path.primary.width+path.coverage_distance*path.primary.spread,
          1e30f,path.primary.artboard_sample,position,path.primary.direction};
      // Light Path Ray Length: the replayed camera ray already travelled to this participant.
      path.receiver_ray.artboard_sample.z=path.coverage_distance;
      hit.distance=0;path.receiver_hit=hit;
      path.transport=begin_transport(path.receiver_ray,instance.shadow_catcher ? kVisibilityPhysical : kVisibilityCamera);
      path.stage=instance.shadow_catcher ? FilmStage::primary_objects : FilmStage::primary_surface;
      if (instance.shadow_catcher) {
        path.receiver_blocked=false;
        path.primary_receiver={};path.primary_receiver.pixel=path.pixel;path.primary_receiver.sample=samples.index;
        path.primary_receiver.prefix_revision=arena.prefix_revision;
        path.primary_receiver.shadows_on_transparent=instance.shadows_on_transparent;
      }
    }
    // Any blocker of an opaque visibility query, or a hit on an object the baseline
    // filters, can change what the baseline traces; misses and catcher or emitter hits cannot.
    if (path.stage==FilmStage::primary_objects && hit.triangle!=~0u && !path.receiver_blocked) {
      path.receiver_blocked=path.query.opaque_visibility || (!scene.instances[hit.instance].shadow_catcher &&
          maximum(v(scene.materials[scene.instances[hit.instance].material].emission))<=0);
    }
    if (advance_transport(scene,path.transport,hit)) {
      path.query=path.transport.query;
      // The baseline's physical queries see only catchers and emitters (kVisibilityBaseline).
      if (path.stage==FilmStage::primary_baseline && path.query.visibility_mask==kVisibilityPhysical)
        path.query.visibility_mask=kVisibilityBaseline;
      return true;
    }
    path.contribution.guide=path.transport.guide;
    if (path.stage==FilmStage::primary_surface) {
      auto& record=path.contribution;
      record.radiance=transport_sample(path.transport);
      // The resolve composites a covered, fully opaque Normal participant as
      // source + (1 - 1) * destination: nothing behind it survives. End the walk just past
      // it instead of shading what it hides. The margin keeps every depth tie in the walk.
      if (record.radiance.a==1 && record.opacity==1 &&
          (record.blend==core::BlendMode::normal || record.blend==core::BlendMode::pass_through)) {
        const auto reach=record.camera_depth-glm::length(v(path.next_primary.origin)-path.primary.origin);
        path.next_primary.limit=glm::min(path.next_primary.limit,reach*(1+1e-4f)+1e-4f);
      }
      emit_primary(path,arena);return !path.contribution_overflow;
    }
    const auto radiance=pod(path.transport.result*path.transport.ao);
    if (path.stage==FilmStage::primary_objects) {
      path.primary_receiver.lighting.with_objects=radiance;
      // The baseline replays the same samples with ordinary objects filtered out. When
      // none was met, it would trace the identical path: reuse the result.
      if (path.receiver_blocked) {
        path.transport=begin_transport(path.receiver_ray,kVisibilityPhysical);
        path.stage=FilmStage::primary_baseline;hit=path.receiver_hit;continue;
      }
    }
    path.primary_receiver.lighting.baseline=radiance;
    if (path.receiver_count==arena.capacity) {path.contribution_overflow=true;path.stage=FilmStage::done;return false;}
    path.contribution.operation=PrimaryOperation::receiver;
    path.contribution.receiver_payload=path.receiver_count;
    arena.receivers[path.receiver_count++]=path.primary_receiver;
    emit_primary(path,arena);return !path.contribution_overflow;
  }
}
}
