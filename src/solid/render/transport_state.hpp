#pragma once

// Included by transport.hpp after the shared material/lighting helpers.
namespace vecto::solid {
// The largest per-type budget (core::kMaxBouncesPerType); the scene's BounceLimits choose.
inline constexpr unsigned max_bounces_per_type=32;
static_assert(4*max_bounces_per_type<256,"Bounce counts are stored in bytes");
enum class TransportStage : std::uint8_t {
  surface, ao_start, ao_wait, shade, shadow_next, shadow_wait, done
};
// Only continuation data crosses kernel boundaries, never a prepared OpenPBR
// BSDF. CPU traversal drives the same continuation synchronously.
// Field order is a GPU storage contract: the live core comes first, then data
// live only while a shadow query is pending, then data live only across an AO
// query. The CUDA queue moves only the segments the suspended stage needs.
struct TransportState {
  glm::vec3 result{},throughput{1},previous_specular{1};
  // Artwork planes the camera segment crossed, in their exact unlit colour, already
  // weighted by the transmittance in front of them (premultiplied). Kept only when
  // the camera path reaches a solid; artistic AO never darkens it.
  glm::vec3 front{};
  OpenPBR_HomogeneousVolume volume{};
  float previous_pdf{},flight_distance{},ao{1};
  // Combined depth for roulette and first-shaded-vertex behavior (at most four budgets).
  std::uint8_t bounce{},diffuse_bounces{},reflection_bounces{},refraction_bounces{},volume_bounces{};
  std::uint8_t shadow_count{},shadow_index{};
  bool previous_nee{},previous_environment{},continues{},shadow_environment{};
  // The camera ray reached a covered (stochastically opaque) surface: the sample's alpha.
  bool covered{};
  DenoiserGuide guide{{1,1,1},{0,0,0}};
  TransportStage stage{TransportStage::surface};
  // Packed beside the stage, before the omitted ray tail. A shadow/AO query has
  // its own participation and must never overwrite this parent path classification.
  std::uint8_t visibility_mask{kVisibilityPhysical};
  // Camera rays pass through shadow catchers (the foreground of a catcher film). Read
  // at any catcher a camera segment reaches, so it stays with the participation.
  bool transparent_receiver{};
  // Light Path (shader-graph.md 5.3), in the padding before the ray: bits 0-2 what the current
  // ray is (kRayCamera...kRayVolumeScatter), bit 3 set while the bounce counts already include
  // the ray this vertex scattered (its shadow queries undo it), bits 4-7 the see-through
  // surfaces the path crossed (saturating at 15). CameraRay::artboard_sample.z holds how far
  // the ray travelled before its current query's origin.
  std::uint8_t light_path{};
  // CameraRay retains its original film sample before the omitted tail: ray
  // origin/direction, query crossings and visibility are reconstructed at a surface query.
  CameraRay ray{};
  unsigned query_crossings{};
  float visibility{1};
  // Shadow segment. Unoccluded next-event contributions awaiting their visibility
  // queries: one HDR direction, or an area light's illumination and appearance.
  // A pending query carries its own ray, so a suspended path keeps only the
  // contributions not yet resolved, plus the next query's ray when one follows.
  struct PendingShadow {Vec3 contribution;unsigned component;};
  struct ShadowRay {Vec3 direction;float limit;};
  PendingShadow shadows[2]{};
  ShadowRay shadow_rays[2]{};
  Vec3 shadow_origin{};
  // Surface segment: the hit being shaded, live across an AO query.
  ShadingMaterial material{};
  glm::vec3 position{},geometric{},normal{};
  // The coat's normal: the shading normal before a Material graph's Normal output, so Flakes
  // or Bump tilt the base under a smooth coat (Blender's unconnected Coat Normal).
  glm::vec3 coat_normal{};
  float ao_distance{},occlusion{};
  // The queue's query array holds it too. Stored only where the film advances the
  // queue's copy on its own (a receiver's filtered baseline, see film_path.hpp).
  RayQuery query{};
};
SOLID_DEVICE inline TransportState begin_transport(CameraRay ray,std::uint8_t visibility_mask,
    bool transparent_receiver=false) {
  TransportState state;
  state.ray=ray;state.transparent_receiver=transparent_receiver;
  state.visibility_mask=visibility_mask;
  state.query={pod(ray.origin),pod(ray.direction),ray.limit,false,visibility_mask};
  state.volume=openpbr_make_empty_volume();
  return state;
}
SOLID_DEVICE inline bool transport_roulette(TransportState& s,OpenPBR_BsdfLobeType lobe,BounceLimits limits) {
  if (!(maximum(s.throughput)>0)) return false;
  // Transmission includes thin-wall diffuse transmission; reflection covers
  // glossy and perfect-specular reflection. Volume events have their own budget.
  auto& count=(lobe&OpenPBR_BsdfLobeTypeVolume) ? s.volume_bounces :
      (lobe&OpenPBR_BsdfLobeTypeTransmission) ? s.refraction_bounces :
      (lobe&OpenPBR_BsdfLobeTypeDiffuse) ? s.diffuse_bounces : s.reflection_bounces;
  const unsigned limit=(lobe&OpenPBR_BsdfLobeTypeVolume) ? limits.volume :
      (lobe&OpenPBR_BsdfLobeTypeTransmission) ? limits.refraction :
      (lobe&OpenPBR_BsdfLobeTypeDiffuse) ? limits.diffuse : limits.reflection;
  if (count>=(limit<max_bounces_per_type ? limit : max_bounces_per_type)) return false;
  ++count;
  if (++s.bounce>=3) {
    const auto survive=glm::clamp(maximum(s.throughput),.05f,.95f);
    if (s.ray.samples.group(SampleDomain::roulette).value(0)>=survive) return false;
    s.throughput/=survive;
  }
  return true;
}
// Light Path ray kinds (TransportState::light_path bits 0-2): the camera ray, the six BSDF
// scattering kinds (diffuse / glossy / singular, reflected or transmitted) and volume scatter.
inline constexpr unsigned kRayCamera=0,kRayVolumeScatter=7;
inline constexpr std::uint8_t kRayCounted=8;
SOLID_DEVICE inline unsigned transport_ray_kind(OpenPBR_BsdfLobeType lobe) {
  if (lobe&OpenPBR_BsdfLobeTypeVolume) return kRayVolumeScatter;
  const unsigned base=(lobe&OpenPBR_BsdfLobeTypeTransmission) ? 4u : 1u;
  return base+((lobe&OpenPBR_BsdfLobeTypeDiffuse) ? 0u : (lobe&OpenPBR_BsdfLobeTypeSpecular) ? 2u : 1u);
}
// Whether the ray a path is on does not see an instance with these kHidden* bits
// (Instance::hidden_rays). Diffuse reflection and volume scatter are the indirect light;
// glossy and singular reflection the reflections; every transmission the refractions, as Ray
// Switch divides them. Camera rays are the traversal mask's.
SOLID_DEVICE inline bool transport_hidden(std::uint8_t hidden,std::uint8_t light_path) {
  const unsigned kind=light_path&7u;
  if (!hidden || kind==kRayCamera) return false;
  const std::uint8_t bit=kind==1u || kind==kRayVolumeScatter ? kHiddenDiffuse :
      kind<4u ? kHiddenReflection : kHiddenRefraction;
  return (hidden&bit)!=0;
}
// transport_roulette with the Light Path bookkeeping: when the bounce is counted (whether or
// not the path survives) the ray kind becomes the scattered one, marked counted until the next
// surface so this vertex's shadow queries report the depths of the ray that reached it.
SOLID_DEVICE inline bool transport_bounce(TransportState& s,OpenPBR_BsdfLobeType lobe,BounceLimits limits) {
  const auto before=s.bounce;
  const bool survives=transport_roulette(s,lobe,limits);
  if (s.bounce!=before) {
    s.light_path=std::uint8_t((s.light_path&0xf0u)|transport_ray_kind(lobe)|kRayCounted);
    // A new ray starts at the scattering point.
    s.ray.artboard_sample.z=0;
  }
  return survives;
}
// The path continues through a see-through surface (Transparent Depth) from the point it met.
SOLID_DEVICE inline void transport_crossed(TransportState& s) {
  if ((s.light_path>>4)<15u) s.light_path=std::uint8_t(s.light_path+16u);
  s.ray.artboard_sample.z=0;
}
// The ray that reached the current hit, for its Material programs.
SOLID_DEVICE inline ProgramRay transport_program_ray(const TransportState& s) {
  const unsigned kind=s.light_path&7u;
  ProgramRay ray;
  if (kind==kRayCamera) ray.flags=SG_RAY_CAMERA;
  else if (kind==kRayVolumeScatter) ray.flags=SG_RAY_VOLUME_SCATTER;
  else {
    const unsigned lobe=(kind-1u)%3u;
    ray.flags=(lobe==0u ? SG_RAY_DIFFUSE : lobe==1u ? SG_RAY_GLOSSY : SG_RAY_GLOSSY|SG_RAY_SINGULAR)|
        (kind>=4u ? SG_RAY_TRANSMISSION : SG_RAY_REFLECTION);
  }
  ray.depth=s.bounce;ray.diffuse=s.diffuse_bounces;ray.glossy=s.reflection_bounces;
  ray.transmission=s.refraction_bounces;ray.transparent=std::uint8_t(s.light_path>>4);
  ray.travelled=s.ray.artboard_sample.z;
  return ray;
}
// A shadow (or artistic AO) query from the current vertex after `crossings` see-through
// blockers: Is Shadow Ray, with the depths of the ray that reached the vertex.
SOLID_DEVICE inline ProgramRay transport_shadow_ray(const TransportState& s,unsigned crossings) {
  auto ray=transport_program_ray(s);
  ray.flags=SG_RAY_SHADOW;
  ray.travelled=0;
  ray.transparent=std::uint8_t(crossings<255u ? crossings : 255u);
  if (s.light_path&kRayCounted) {
    // Undo the bounce transport_bounce counted for the ray this vertex scattered.
    const auto kind=s.light_path&7u;
    --ray.depth;
    if (kind==1u) --ray.diffuse;
    else if (kind==2u || kind==3u) --ray.glossy;
    else if (kind>=4u && kind<=6u) --ray.transmission;
  }
  return ray;
}
SOLID_DEVICE inline bool transport_segment(TransportState& s) {
  // A new physical/null segment owns fresh dimensions. Shadow/AO resumptions
  // do not advance this address, nor can they shift later scattering samples.
  ++s.ray.samples.segment;
  s.stage=TransportStage::surface;
  // Transparent camera crossings keep the far clip; physical paths are unclipped.
  const float limit=s.visibility_mask==kVisibilityCamera ? glm::max(0.f,s.ray.limit-s.flight_distance) : 1e30f;
  s.query={pod(s.ray.origin),pod(s.ray.direction),limit,false,s.visibility_mask};
  return true;
}
SOLID_DEVICE inline bool transport_done(TransportState& s) {
  s.stage=TransportStage::done;return false;
}
// A finished path as one premultiplied film sample. Camera rays that reach no solid
// add nothing (the canvas shows what they see), including artwork they crossed.
SOLID_DEVICE inline Pixel transport_sample(const TransportState& s) {
  if (!s.covered) return {};
  const auto color=s.result*s.ao+s.front;
  return {color.r,color.g,color.b,1};
}
}
