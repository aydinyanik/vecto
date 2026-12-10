#pragma once
// Primary rays of the artboard camera (core::CameraView), shared by the CPU and
// CUDA transport. The numbers come from core::camera_intrinsics, the same pixel
// mapping CameraView::project composes, so a 2.5D card and its solid coincide.
// Built on the host by make_ray_camera (ray_camera_view.hpp).
#include "scene.hpp"
#include "sobol_sampling.hpp"
#include "vecto/core/lens_model.hpp"
#include "vecto/core/shader_camera.hpp"
#ifndef GLM_FORCE_CTOR_INIT // Normally a target-wide definition (cmake/solid.cmake).
#define GLM_FORCE_CTOR_INIT
#endif
#include <glm/glm.hpp>

#if defined(__CUDACC__)
#define SOLID_CAMERA_FN __device__ inline
#define SOLID_CAMERA_OUTLINED __device__ __noinline__
#else
#define SOLID_CAMERA_FN inline
#define SOLID_CAMERA_OUTLINED inline
#endif

namespace vecto::solid {
SOLID_CAMERA_FN glm::vec3 v(Vec3 p) { return {p.x,p.y,p.z}; }
SOLID_CAMERA_FN Vec3 pod(glm::vec3 p) { return {p.x,p.y,p.z}; }

// Plain data copied verbatim into CUDA launch parameters.
struct RayCamera {
  // Film-normalized (u,v) in [0,1]^2 -> artboard pixels:
  // a = film[0]*u + film[1]*v + film[2], b = film[3]*u + film[4]*v + film[5].
  float film[6]{1,0,0, 0,1,0};
  // core::CameraIntrinsics: view (x,y,z) lands on artboard pixels (fx*x/z+cx, fy*y/z+cy),
  // or (fx*x+cx, fy*y+cy) when orthographic. View +Z points away from the camera.
  float fx{1}, fy{1}, cx{}, cy{};
  // Row-major affine 3x4, renderer world from view (artboard pixels).
  float world_from_view[12]{1,0,0,0, 0,1,0,0, 0,0,1,0};
  float world_per_view{1};   // Length scale of world_from_view.
  float origin_depth{};      // View depth where primary rays start (near clip).
  float far_depth{};         // View depth where primary rays end (far clip); 0: unbounded.
  // Thin lens: aperture disc radius in view units, the in-focus view depth and,
  // for orthographic views, the distance from the aperture plane to that depth.
  float lens_radius{}, focus_depth{1}, lens_distance{1};
  unsigned orthographic{};
  // Lens distortion (TRACK-004; core lens_model.hpp, the lens camera_view_lens gives the camera's
  // cards): film pixels are raw artboard pixels, raw = lens_centre + lens_focal d((ideal - lens_centre)
  // / lens_focal). A ray leaves through the ideal pixel of its raw pixel; outside the lens's invertible
  // domain it has a zero limit (nothing is traced there, as nothing of a card is drawn there).
  // lens_model ~0u: the pinhole camera.
  float lens_terms[5]{};                 // k1, k2, k3, p1, p2
  float lens_focal{1}, lens_centre[2]{};
  float lens_rho_limit{}, lens_ideal_limit{}; // lens_radial_domain, lens_ideal_limit (may be infinite)
  unsigned lens_model{~0u};
  // The film's camera receiver proxy (Instance::camera_proxy): texture (u,v) -> the ideal artboard pixel on
  // whose pinhole ray it lies, 2x3 row-major (SolidSceneCache::ray_camera; camera_proxy_texel).
  float proxy_map[6]{1,0,0, 0,1,0};
  // Texture Coordinate's Camera and Window (shader-graph.md 5.3): this camera for document-space
  // points, its frame the CameraView's (core::shader::shader_camera; mode 0 without one).
  core::shader::ShaderCamera shading;
};
// `limit`: world distance from the origin to the far clip plane along the ray. It bounds
// the camera segment only (pass-through crossings included), never scattered rays.
struct CameraRay {
  PathSamples samples; float spread{}, width{}, limit{1e30f};
  // xy: original raw film sample; zw: in the padding preserving the wavefront's 16-byte chunk
  // layout, the transport's travelled distance (z, transport_state.hpp) and the shaded vertex's
  // Bevel reach (w: negative at the vertex, positive while its ray passes the object's own faces;
  // transport_step.hpp bevel_outward).
  glm::vec4 artboard_sample{};
  glm::vec3 origin, direction;
};
struct PrimaryRay { glm::vec3 origin, direction; float spread{}, width{}, limit{1e30f}; };

// Shirley-Chiu concentric mapping: (.5,.5) is the disc centre.
SOLID_CAMERA_FN glm::vec2 concentric_disc(float u, float w) {
  const float a=2*u-1, b=2*w-1;
  if (a==0 && b==0) return {0,0};
  constexpr float quarter=.78539816339744831f;
  if (a*a>b*b) return a*glm::vec2(glm::cos(quarter*b/a),glm::sin(quarter*b/a));
  return b*glm::vec2(glm::sin(quarter*a/b),glm::cos(quarter*a/b));
}
// The ideal artboard pixel of a raw artboard pixel, with the lens's shared inverse
// (core::lens_undistort_normalised), and how many ideal pixels one raw pixel spans there; not
// `inside` the invertible domain: the raw pixel. Outlined on the device (only lens cameras execute
// it) and passed by value, so the pinhole path keeps its registers.
struct LensFilmPoint { float a, b, footprint; bool inside; };
SOLID_CAMERA_OUTLINED LensFilmPoint camera_lens_ideal(const RayCamera& c, float a, float b) {
  const auto model=static_cast<core::LensModelKind>(c.lens_model);
  const auto* k=c.lens_terms;
  const float f=c.lens_focal, u=(a-c.lens_centre[0])/f, w=(b-c.lens_centre[1])/f;
  float x{},y{};
  if (!core::lens_undistort_normalised(model,k[0],k[1],k[2],k[3],k[4],u,w,c.lens_rho_limit,c.lens_ideal_limit,x,y))
    return {a,b,1,false};
  float raw_x{},raw_y{},j[4]{};
  core::lens_distort_jacobian(model,k[0],k[1],k[2],k[3],k[4],x,y,raw_x,raw_y,j);
  // The domain has det > 0, but float rounding can lose it in every branch (the radial inverse never
  // checks it): a fisheye's Jacobian near its 90-degree rays, a fold's float-rounded radius. A point
  // without a positive, finite det (or footprint) is outside: no ray, never a NaN footprint.
  const float det=j[0]*j[3]-j[1]*j[2], footprint=1/glm::sqrt(det);
  if (!(det>0) || !core::lens_finite(footprint) || !core::lens_finite(x) || !core::lens_finite(y)) return {a,b,1,false};
  return {c.lens_centre[0]+f*x,c.lens_centre[1]+f*y,footprint,true};
}
// The texel a camera receiver proxy shows to a lens camera (RayCamera::proxy_map: texture (u,v) -> the
// ideal artboard pixel on whose pinhole ray it lies). A ray from raw pixel P leaves through ideal
// pixel I(P) and meets the proxy there; the flat artwork the canvas draws at P is the texel at the
// forward-distorted pixel D(I(P)) = P. `scale`: the raw pixels one ideal pixel spans there (texture
// level of detail). Outlined on the device: only lens cameras execute it.
struct ProxyTexel { float u, v, scale; };
SOLID_CAMERA_OUTLINED ProxyTexel camera_proxy_texel(const RayCamera& c, float u, float v) {
  const auto* map=c.proxy_map;
  const auto model=static_cast<core::LensModelKind>(c.lens_model);
  const auto* k=c.lens_terms;
  const float f=c.lens_focal;
  const float a=map[0]*u+map[1]*v+map[2], b=map[3]*u+map[4]*v+map[5];
  float raw_x{},raw_y{},j[4]{};
  core::lens_distort_jacobian(model,k[0],k[1],k[2],k[3],k[4],(a-c.lens_centre[0])/f,(b-c.lens_centre[1])/f,raw_x,raw_y,j);
  const float da=c.lens_centre[0]+f*raw_x-map[2], db=c.lens_centre[1]+f*raw_y-map[5];
  const float det=map[0]*map[4]-map[1]*map[3];
  const float nu=(map[4]*da-map[1]*db)/det, nv=(map[0]*db-map[3]*da)/det, scale=glm::sqrt(glm::abs(j[0]*j[3]-j[1]*j[2]));
  if (!core::lens_finite(nu) || !core::lens_finite(nv) || !core::lens_finite(scale)) return {u,v,1};
  return {nu,nv,scale};
}
// A ray through film-normalized (u,v); lens_u/lens_w pick the aperture point.
// `pixel` is the film pixel's extent (1/width, 1/height) for ray differentials.
SOLID_CAMERA_FN PrimaryRay primary_ray(const RayCamera& c, float u, float w, float lens_u = .5f,
    float lens_w = .5f, glm::vec2 pixel = {0,0}) {
  float a=c.film[0]*u+c.film[1]*w+c.film[2], b=c.film[3]*u+c.film[4]*w+c.film[5];
  LensFilmPoint ideal{a,b,1,true};
  if (c.lens_model!=~0u) {ideal=camera_lens_ideal(c,a,b);a=ideal.a;b=ideal.b;}
  const float x=(a-c.cx)/c.fx, y=(b-c.cy)/c.fy;
  const auto lens=c.lens_radius*concentric_disc(lens_u,lens_w);
  // Artboard pixels covered by one film pixel, as a view-space angle or width.
  float covered=glm::max(glm::length(glm::vec2(c.film[0],c.film[3]))*pixel.x,
      glm::length(glm::vec2(c.film[1],c.film[4]))*pixel.y)*glm::max(1/glm::abs(c.fx),1/glm::abs(c.fy));
  if (c.lens_model!=~0u) covered*=ideal.footprint;
  glm::vec3 origin, direction;
  if (c.orthographic) {
    const glm::vec3 focus(x,y,c.focus_depth);
    origin=glm::vec3(x+lens.x,y+lens.y,c.focus_depth-c.lens_distance);
    direction=c.lens_radius>0 ? focus-origin : glm::vec3(0,0,1);
  } else {
    origin=glm::vec3(lens.x,lens.y,0);
    direction=glm::vec3(x,y,1)*c.focus_depth-origin;
  }
  origin+=direction*((c.origin_depth-origin.z)/direction.z);
  const auto* m=c.world_from_view;
  const glm::vec3 world_origin(m[0]*origin.x+m[1]*origin.y+m[2]*origin.z+m[3],
      m[4]*origin.x+m[5]*origin.y+m[6]*origin.z+m[7], m[8]*origin.x+m[9]*origin.y+m[10]*origin.z+m[11]);
  const glm::vec3 world_direction(m[0]*direction.x+m[1]*direction.y+m[2]*direction.z,
      m[4]*direction.x+m[5]*direction.y+m[6]*direction.z, m[8]*direction.x+m[9]*direction.y+m[10]*direction.z);
  float limit=1e30f;
  if (c.far_depth>0) limit=glm::max(0.f,(c.far_depth-origin.z)/direction.z)*glm::length(world_direction);
  if (!ideal.inside) limit=0;
  return {world_origin,glm::normalize(world_direction),c.orthographic ? 0.f : covered,
      c.orthographic ? covered*c.world_per_view : 0.f,limit};
}
SOLID_CAMERA_FN CameraRay camera_ray(const RayCamera& camera,unsigned x,unsigned y,unsigned width,unsigned height,
    unsigned sample) {
  const PathSamples samples{sample,sample_hash(y*width+x),0};
  const auto jitter=samples.group(SampleDomain::camera);
  const auto ray=primary_ray(camera,(float(x)+jitter.value(0))/float(width),(float(y)+jitter.value(1))/float(height),
      jitter.value(2),jitter.value(3),{1.f/float(width),1.f/float(height)});
  const float u=(float(x)+jitter.value(0))/float(width),w=(float(y)+jitter.value(1))/float(height);
  return {samples,ray.spread,ray.width,ray.limit,
      {camera.film[0]*u+camera.film[1]*w+camera.film[2],camera.film[3]*u+camera.film[4]*w+camera.film[5],0,0},ray.origin,ray.direction};
}
}
#undef SOLID_CAMERA_FN
#undef SOLID_CAMERA_OUTLINED
