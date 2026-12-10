#pragma once

namespace vecto::solid {
// One traversal result for a pending shadow query. Returns true while the query must
// continue past a partially opaque blocker; visibility is final otherwise.
// `ray` is the shadow ray for Light Path (transport_shadow_ray).
SOLID_DEVICE inline bool shadow_crossing(const TransportScene& scene,RayQuery& query,float& visibility,
    unsigned& crossings,const PathSamples& samples,bool environment,unsigned component,Hit hit,ProgramRay ray) {
  if (hit.triangle==~0u) return false;
  ray.transparent=std::uint8_t(crossings<255u ? crossings : 255u);
  // An object that casts no shadows (kHiddenShadow) is not there for the query. A scene with
  // one never takes the opaque shortcut (opaque_shadow_scene), whose hits name no instance.
  const bool casts=query.opaque_visibility || !(scene.instances[hit.instance].hidden_rays&kHiddenShadow);
  if (environment) {
    if (casts) visibility*=query.opaque_visibility ? 0.f : 1-hit_coverage(scene,hit,v(query.direction),0,ray);
    if (!(visibility>0)) return false;
    query.origin=pod(v(query.origin)+v(query.direction)*(hit.distance+1e-4f));return true;
  }
  const auto domain=component ? SampleDomain::shadow_appearance : SampleDomain::shadow_illumination;
  if (casts && (query.opaque_visibility ||
          samples.covered(hit_coverage(scene,hit,v(query.direction),0,ray),domain,crossings++))) {
    visibility=0;return false;
  }
  query.limit-=hit.distance+1e-4f;
  query.origin=pod(v(query.origin)+v(query.direction)*(hit.distance+1e-4f));
  return query.limit>0;
}
// A traced Bevel (shader-graph.md 5.4) shades its hit as the rounded edge its normal describes.
// With its reach > 0 (twice the Radius, World), a direction on the bevelled normal's side leaves
// the surface even where it dips below the flat face, as it leaves a rounded edge; clipped at the
// flat face, and shadowed by its terminator, each side of an edge would lose a different part of
// its light and the faces would meet in a hard seam. Such rays pass through the object's own
// faces within the reach (advance_transport): the rounded edge has no corner to stop them.
SOLID_DEVICE inline bool bevel_outward(glm::vec3 normal,glm::vec3 geometric,float reach,glm::vec3 direction) {
  return glm::dot(normal,direction)>0 && (glm::dot(geometric,direction)>0 || reach>0);
}
// Whether a Bevel shadow ray below its flat face passes `hit`: within `reach` of the shading
// point (`travelled` so far), an own face it leaves from inside, or the flat face it started
// 1e-4 above (its plane lies that close to the ray's origin).
SOLID_DEVICE inline bool bevel_passes(const TransportScene& scene,const RayQuery& query,Hit hit,float travelled,
    float reach) {
  if (hit.triangle==~0u || !(travelled+hit.distance<reach)) return false;
  const auto geometric=hit_normal(scene,hit);
  const auto facing=glm::dot(geometric,v(query.direction));
  return facing>0 || hit.distance*-facing<2e-4f;
}
// Resume after exactly one query. Sample addresses, coverage decisions and estimator
// order are identical on both backends; suspension never truncates a path.
SOLID_OUTLINED bool advance_transport(const TransportScene& scene,TransportState& s,Hit hit) {
  auto& [samples,spread,footprint,camera_limit,artboard_sample,origin,direction]=s.ray;
  hit.primary_sample=s.stage==TransportStage::surface && s.visibility_mask==kVisibilityCamera;
  hit.artboard_x=artboard_sample.x;hit.artboard_y=artboard_sample.y;
  for (;;) switch (s.stage) {
    case TransportStage::surface: {
      s.light_path&=std::uint8_t(~kRayCounted);
      if (maximum(s.volume.albedo)>0 && maximum(s.volume.extinction_coefficient)>0) {
        float distance=1e30f;
        const auto volume_samples=samples.group(SampleDomain::volume);
        openpbr_sample_event_distance(s.volume,s.throughput,volume_samples.value(0),distance);
        if (distance<(hit.triangle==~0u ? 1e30f : hit.distance)) {
          s.throughput*=openpbr_calculate_weight_for_event_at_distance(s.volume,s.throughput,distance);
          if (!transport_bounce(s,OpenPBR_BsdfLobeTypeVolume,scene.bounces)) return transport_done(s);
          origin+=distance*direction;footprint+=distance*spread;
          const auto u=volume_samples.value(1),v0=volume_samples.value(2);
          direction=openpbr_sample_anisotropic_phase_function(s.volume,-direction,glm::vec2(u,v0));
          spread=glm::max(spread,.25f);
          s.previous_nee=false;s.previous_environment=false;s.previous_pdf=0;s.flight_distance=0;
          s.previous_specular=glm::vec3(0);
          s.visibility_mask=kVisibilityPhysical;
          return transport_segment(s);
        }
        if (hit.triangle!=~0u)
          s.throughput*=openpbr_calculate_weight_for_surface_at_distance(s.volume,s.throughput,hit.distance);
      } else if (hit.triangle!=~0u) s.throughput*=glm::exp(-s.volume.extinction_coefficient*hit.distance);
      if (hit.triangle==~0u) {
        const auto weight=s.previous_environment ? mis(s.previous_pdf,environment_pdf(scene,direction)) : 1.f;
        s.result+=s.throughput*environment_radiance(scene,direction,s.visibility_mask==kVisibilityCamera)*weight;
        return transport_done(s);
      }
      s.flight_distance += hit.distance;
      footprint += hit.distance * spread;
      // A culled back face, or an object this kind of secondary ray does not see (transport_hidden).
      if (source_backface(scene, hit, direction) ||
          transport_hidden(scene.instances[hit.instance].hidden_rays, s.light_path)) {
        origin += direction * (hit.distance + 1e-4f);
        artboard_sample.z += hit.distance + 1e-4f;
        return transport_segment(s);
      }
      s.geometric=hit_normal(scene,hit,&s.normal);
      // A ray a Bevel sent below its flat face (bevel_outward) leaves the rounded edge the Bevel
      // shades: it passes through the object's own faces from inside within the Bevel's reach.
      if (artboard_sample.w>0 && s.flight_distance<artboard_sample.w && glm::dot(s.geometric,direction)>0) {
        origin += direction * (hit.distance + 1e-4f);
        artboard_sample.z += hit.distance + 1e-4f;
        return transport_segment(s);
      }
      const auto surface_footprint=footprint/glm::max(.01f,glm::abs(glm::dot(s.geometric,direction)));
      glm::vec3 program_normal(0);
      glm::vec3 program_coat_normal(0);
      float bevel_reach=0;
      s.material=hit_material(scene,hit,surface_footprint,direction,&program_normal,transport_program_ray(s),&samples,
          &bevel_reach,&program_coat_normal);
      // This vertex's Bevel reach (front faces only), negative until a continuation needs it.
      artboard_sample.w=glm::dot(s.geometric,direction)<0 ? -bevel_reach : 0.f;
      if(s.material.gltf)s.normal=source_normal(scene,hit,s.normal,surface_footprint);
      // The coat keeps the surface normal unless the graph's Coat Normal is connected.
      s.coat_normal=glm::dot(program_coat_normal,program_coat_normal)>0 ? program_coat_normal : s.normal;
      if(glm::dot(program_normal,program_normal)>0)s.normal=program_normal;
      s.position=origin+hit.distance*direction;
      if (s.visibility_mask==kVisibilityCamera && scene.instances[hit.instance].shadow_catcher && s.transparent_receiver) {
        origin=s.position+direction*1e-4f;
        artboard_sample.z+=hit.distance+1e-4f;
        return transport_segment(s);
      }
      // Area lights are invisible to camera rays, like the environment: they light,
      // reflect and cast shadows, but the traced layer never draws the panel itself.
      if (s.visibility_mask==kVisibilityCamera && scene.instances[hit.instance].light_index!=~0u) {
        origin=s.position+direction*1e-4f;
        artboard_sample.z+=hit.distance+1e-4f;
        return transport_segment(s);
      }
      if (s.material.thin_walled && glm::dot(s.geometric,direction)>0) {
        s.geometric=-s.geometric;s.normal=-s.normal;s.coat_normal=-s.coat_normal;
      }
      if (glm::dot(s.normal,s.geometric)<=0) s.normal=s.geometric;
      if (glm::dot(s.coat_normal,s.geometric)<=0) s.coat_normal=s.geometric;
      const auto facing=glm::dot(s.geometric,-direction)>=0 ? -direction : direction;
      s.normal=glm::normalize(s.normal+facing*glm::max(0.f,1e-4f-glm::dot(s.normal,facing)));
      s.coat_normal=glm::normalize(s.coat_normal+facing*glm::max(0.f,1e-4f-glm::dot(s.coat_normal,facing)));
      if (s.visibility_mask==kVisibilityCamera && s.material.holdout) {
        // Artwork on the camera segment: the canvas draws it crisply and the sample
        // stays empty unless a solid follows. In front of a solid it composites in its
        // exact unlit colour with continuous transmittance, so translucent artwork over
        // a solid is neither lit nor attenuated twice (srcOver on the canvas then
        // yields front + transmittance * solid exactly).
        // The radiometric texel (artwork_color), not the scattering material's clamped
        // reflectance: HDR and wide-gamut artwork composites exactly as drawn.
        const auto artwork=artwork_color(scene,hit,surface_footprint);
        const auto alpha=glm::clamp(artwork.w,0.f,1.f);
        s.front+=s.throughput*glm::vec3(artwork);
        s.throughput*=1-alpha;
        if (!(maximum(s.throughput)>1e-3f)) return transport_done(s); // Opaque artwork: the canvas shows it.
        origin=s.position+direction*1e-4f;
        transport_crossed(s);
        return transport_segment(s);
      }
      if (!samples.covered(s.material.opacity)) {
        if (!s.material.thin_walled)
          s.volume=glm::dot(s.geometric,direction)<0 ?
              surface_volume(s.material) : openpbr_make_empty_volume();
        origin=s.position+direction*1e-4f;
        transport_crossed(s);
        return transport_segment(s);
      }
      if (!s.bounce) {
        s.covered=true;
        const auto albedo=maximum(v(s.material.emission))>0 ? glm::vec3(1) :
            glm::mix(v(s.material.color),glm::vec3(1),s.material.transmission*(1-s.material.metalness));
        s.guide={pod(glm::clamp(albedo,glm::vec3(0),glm::vec3(1))),
            pod(glm::dot(s.normal,-direction)>=0 ? s.normal : -s.normal)};
      }
      if(s.material.unlit) {s.result+=s.throughput*v(s.material.color);return transport_done(s);}
      const auto index=scene.instances[hit.instance].light_index;
      if (index!=~0u || maximum(v(s.material.emission))>0) {
        if (glm::dot(s.normal,-direction)>0) {
          glm::vec3 weight(1);
          if (index!=~0u) {
            const auto& light=scene.lights[index];
            const auto illumination=area_light_hit_weight(light,s.position,-direction,
                s.flight_distance,scene.light_count+scene.environment_count,s.previous_nee,s.previous_pdf);
            const auto appearance=area_light_hit_weight(area_light_appearance(light),s.position,-direction,
                s.flight_distance,scene.light_count+scene.environment_count,s.previous_nee,s.previous_pdf);
            weight=glm::mix(glm::vec3(illumination),glm::vec3(appearance),s.previous_specular);
          }
          s.result+=s.throughput*v(s.material.emission)*weight;
        }
        if(!s.material.gltf) return transport_done(s);
      }
      s.stage=TransportStage::ao_start;break;
    }
    case TransportStage::ao_start: {
      s.stage=TransportStage::shade;
      if (s.bounce || !(s.material.ao_strength>0) || !(s.material.ao_radius>1e-4f)) break;
      const auto normal=glm::dot(s.geometric,-direction)>=0 ? s.geometric : -s.geometric;
      s.query={pod(s.position+normal*1e-4f),pod(ao_direction(normal,samples.group(SampleDomain::ambient_occlusion))),
          s.material.ao_radius,false,kVisibilityPhysical};
      s.ao_distance=0;s.visibility=1;s.occlusion=0;s.query_crossings=0;
      s.stage=TransportStage::ao_wait;return true;
    }
    case TransportStage::ao_wait: {
      if (hit.triangle!=~0u) {
        s.ao_distance+=hit.distance;
        const auto& blocker=scene.materials[scene.instances[hit.instance].material];
        if (maximum(v(blocker.emission))==0 && !(scene.instances[hit.instance].hidden_rays&kHiddenAo)) {
          const auto opacity=hit_coverage(scene,hit,v(s.query.direction),footprint,
              transport_shadow_ray(s,s.query_crossings));
          s.occlusion+=s.visibility*opacity*glm::max(0.f,1-s.ao_distance/s.material.ao_radius);
          s.visibility*=1-opacity;
        }
        s.ao_distance+=1e-4f;
        if (++s.query_crossings<64 && s.visibility>0 && s.ao_distance<s.material.ao_radius) {
          s.query.origin=pod(v(s.query.origin)+v(s.query.direction)*(hit.distance+1e-4f));
          s.query.limit=s.material.ao_radius-s.ao_distance;return true;
        }
      }
      s.ao=1-s.material.ao_strength*glm::clamp(s.occlusion,0.f,1.f);
      s.stage=TransportStage::shade;break;
    }
    case TransportStage::shade: {
      // Prepare the vertex's BSDF exactly once. Emitter evaluation and scattering
      // share it; shadow queries then resolve visibility only. Sample domains are
      // explicit, so this ordering consumes the same addresses as sequential stages.
      const auto bsdf=prepare_surface(scene,s.material,s.normal,s.coat_normal,-direction,s.throughput);
      s.shadow_count=0;s.shadow_index=0;s.shadow_environment=false;
      s.shadow_origin=pod(s.position+s.geometric*1e-4f);
      // A traced Bevel's reach (bevel_outward); the terminator of its rounded edge is its normal.
      const auto bevel=-artboard_sample.w;
      const auto terminator=bevel>0 ? s.normal : s.geometric;
      const auto count=scene.light_count+scene.environment_count;
      const bool lit=count && glm::dot(s.normal,-direction)>0 && glm::dot(s.geometric,-direction)>0;
      // Sample one emitter, rather than doing a complete HDR and area-light
      // estimator at every vertex. The chosen category never triggers the other.
      const auto selected=lit && count>1 ? samples.group(SampleDomain::emitter).integer(0,count) : 0u;
      const bool area=selected<scene.light_count;
      const auto components=!lit ? 0u : !area ? 1u : scene.lights[selected].spread_cosine>0 ? 2u : 1u;
      // The emitter directions (two area-light components with spread), then the
      // scattering direction, share one surface_eval site, so the kernel holds a
      // single inlined copy of the BSDF evaluation.
      BsdfDirection scatter;
      SOLID_NO_UNROLL
      for (unsigned k=0;k<=components;++k) {
        glm::vec3 toward;
        AreaLightSample light_sample;float environment=0;
        if (k==components) {
          const auto bsdf_samples=samples.group(SampleDomain::bsdf);
          if (!sample_surface(bsdf,glm::vec3(bsdf_samples.value(0),bsdf_samples.value(1),bsdf_samples.value(2)),scatter)) {
            scatter.pdf=0;break;
          }
          // Delta lobes carry their sampled weight and pdf.
          if (scatter.delta()) break;
          toward=scatter.direction;
        } else if (area) {
          const auto& source=scene.lights[selected];
          light_sample=sample_area_light(k==1 ? area_light_appearance(source) : source,s.position,count,
              samples.group(k ? SampleDomain::area_appearance : SampleDomain::area_illumination));
          toward=light_sample.direction;
          if (!(light_sample.weight>0) || !bevel_outward(s.normal,s.geometric,bevel,toward)) continue;
        } else {
          toward=sample_environment(scene.environments[selected-scene.light_count],samples.group(SampleDomain::environment));
          environment=bevel_outward(s.normal,s.geometric,bevel,toward) ? environment_pdf(scene,toward) : 0.f;
          if (!(environment>0)) continue;
        }
        const auto excluded=k==components ? scatter.lobe : -1;
        auto [evaluated,pdf]=surface_eval(bsdf,toward,excluded);
        if (k==components) {
          // The sampled mixture; the weight includes the cosine, as openpbr_sample's.
          add_sampled_leaf(bsdf,scatter,evaluated,pdf);
          scatter.pdf=pdf;
          if (pdf>0) scatter.value=openpbr_scale_diffuse_specular(evaluated,1/pdf);
          break;
        }
        const auto shadowing=smooth_shadowing(s.normal,terminator,-direction,toward);
        // PendingShadow::component bit 1: a Bevel ray below the flat face (bevel_passes).
        const unsigned below=bevel>0 && glm::dot(s.geometric,toward)<=0 ? 2u : 0u;
        if (!area) {
          const auto contribution=s.throughput*s.material.occlusion*environment_radiance(scene,toward)*
              openpbr_get_sum_of_diffuse_specular(evaluated)*mis(environment,pdf)/environment*shadowing;
          s.shadow_rays[s.shadow_count]={pod(toward),1e30f};s.shadows[s.shadow_count++]={pod(contribution),below};
          s.shadow_environment=true;
          continue;
        }
        const auto& source=scene.lights[selected];
        const auto emission=v(scene.materials[scene.instances[source.instance].material].emission);
        const auto value=source.spread_cosine>0 ? (k==0 ? evaluated.diffuse : evaluated.specular) :
            openpbr_get_sum_of_diffuse_specular(evaluated);
        const auto ratio=pdf*light_sample.inverse_pdf;
        const auto contribution=s.throughput*value*emission*light_sample.weight/(1+ratio*ratio)*shadowing;
        const auto offset=light_sample.position-v(s.shadow_origin);
        // The appearance component always has spread, so only illumination can be collimated.
        const auto shadow_direction=k==0 && source.spread_sine==0 ? toward : glm::normalize(offset);
        const auto limit=glm::dot(offset,shadow_direction)-2e-4f;
        if (!(limit>0)) {s.result+=contribution;continue;}
        s.shadow_rays[s.shadow_count]={pod(shadow_direction),limit};s.shadows[s.shadow_count++]={pod(contribution),k|below};
      }
      // Scatter with the pre-scattering throughput used by both estimators above.
      // The continuation segment begins only after every shadow query resolved.
      s.continues=false;
      const auto next=scatter.direction;
      // A Bevel reflection below the flat face (bevel_outward) leaves the surface.
      const bool bevelled=bevel>0 && glm::dot(s.normal,next)>0 && glm::dot(s.geometric,next)<=0;
      if (scatter.pdf>0 && (glm::dot(s.normal,next)*glm::dot(s.geometric,next)>0 || bevelled)) {
        const auto total=openpbr_get_sum_of_diffuse_specular(scatter.value);
        s.previous_specular=glm::clamp(scatter.value.specular/glm::max(total,glm::vec3(1e-30f)),glm::vec3(0),glm::vec3(1));
        s.throughput*=total*s.material.occlusion*smooth_shadowing(s.normal,terminator,-direction,next);
        s.volume=!s.material.thin_walled && glm::dot(s.geometric,next)<0 && !bevelled ?
            surface_volume(s.material) : openpbr_make_empty_volume();
        if (transport_bounce(s,scatter.type,scene.bounces)) {
          const bool outward=glm::dot(s.geometric,next)>0 || bevelled;
          s.previous_pdf=scatter.pdf;
          s.previous_nee=scene.light_count && glm::dot(s.geometric,-direction)>0 && outward;
          s.previous_environment=scene.environment_count && glm::dot(s.normal,-direction)>0 &&
              glm::dot(s.geometric,-direction)>0 && outward;
          // It passes the object's own faces within the reach (the surface stage).
          if (bevelled) artboard_sample.w=bevel;
          s.flight_distance=0;
          origin=s.position+s.geometric*(glm::dot(s.geometric,next)>0 ? 1e-4f : -1e-4f);
          direction=next;spread=glm::max(spread,s.material.roughness*.25f);
          s.continues=true;
          s.visibility_mask=kVisibilityPhysical;
        }
      }
      s.stage=TransportStage::shadow_next;
      break;
    }
    case TransportStage::shadow_next: {
      if (s.shadow_index>=s.shadow_count) return s.continues ? transport_segment(s) : transport_done(s);
      const auto& shadow=s.shadow_rays[s.shadow_index];
      // A Bevel ray below the flat face needs the nearest hits to pass its own faces.
      const bool opaque=scene.opaque_shadows && !(s.shadows[s.shadow_index].component&2u);
      s.query={s.shadow_origin,shadow.direction,shadow.limit,opaque,kVisibilityPhysical};
      s.visibility=1;s.query_crossings=0;
      s.stage=TransportStage::shadow_wait;return true;
    }
    case TransportStage::shadow_wait: {
      const auto& shadow=s.shadows[s.shadow_index];
      if ((shadow.component&2u) && bevel_passes(scene,s.query,hit,glm::length(v(s.query.origin)-v(s.shadow_origin)),
              glm::abs(artboard_sample.w))) {
        s.query.origin=pod(v(s.query.origin)+v(s.query.direction)*(hit.distance+1e-4f));
        s.query.limit-=hit.distance+1e-4f;
        if (s.query.limit>0) return true;
      } else if (shadow_crossing(scene,s.query,s.visibility,s.query_crossings,samples,s.shadow_environment,
                     shadow.component&1u,hit,transport_shadow_ray(s,s.query_crossings))) {
        return true;
      }
      if (s.visibility>0) s.result+=v(shadow.contribution)*s.visibility;
      ++s.shadow_index;s.stage=TransportStage::shadow_next;break;
    }
    case TransportStage::done: return false;
  }
}
}
