#include "ray_camera_view.hpp"
#include "vecto/core/camera_lens.hpp"
#include "vecto/core/shader_camera_view.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::solid {
FilmMapping artboard_film(const core::CameraView& view) noexcept {
  return {view.width,0,0, 0,view.height,0};
}
FilmMapping film_for_region(core::Rect region) noexcept {
  return {region.width,0,region.x, 0,region.height,region.y};
}
core::SpatialMatrix world_from_artboard() noexcept {
  constexpr double s=kWorldUnitsPerPixel;
  return {{s,0,0,0, 0,-s,0,0, 0,0,-s,0, 0,0,0,1}};
}
RayCamera make_ray_camera(const core::CameraView& view, const FilmMapping& film, double nearest_scene_depth) {
  const auto intrinsics=core::camera_intrinsics(view);
  const auto view_from_world=core::inverse(view.world_to_view);
  if (!view_from_world || !std::isfinite(intrinsics.fx) || !std::isfinite(intrinsics.fy) ||
      intrinsics.fx==0 || intrinsics.fy==0)
    throw std::runtime_error("The camera view cannot generate rays");
  RayCamera camera;
  const double mapping[6]{film.xx,film.xy,film.x0,film.yx,film.yy,film.y0};
  for (unsigned n=0;n<6;++n) camera.film[n]=float(mapping[n]);
  camera.fx=float(intrinsics.fx);camera.fy=float(intrinsics.fy);
  camera.cx=float(intrinsics.cx);camera.cy=float(intrinsics.cy);
  camera.orthographic=intrinsics.orthographic;
  // Shader inputs read document space, which is the artboard's (world_from_artboard scales it).
  camera.shading=core::shader::shader_camera(view,core::SpatialMatrix{});
  const auto world=core::compose(world_from_artboard(),*view_from_world);
  for (unsigned row=0;row<3;++row)
    for (unsigned column=0;column<4;++column) camera.world_from_view[row*4+column]=float(world.m[row*4+column]);
  const auto& m=world.m;
  const double determinant=m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8]);
  camera.world_per_view=float(std::cbrt(std::abs(determinant)));
  // Depth clipping starts rays at the near plane. The implicit front view composes
  // every depth, so its orthographic rays start just before the nearest geometry.
  if (view.clip_depth) {
    camera.origin_depth=float(view.near_depth());
    // The cards' far plane (CameraView::far_depth) ends the camera rays too.
    if (std::isfinite(view.far_depth()) && view.far_depth()>view.near_depth()) camera.far_depth=float(view.far_depth());
  } else if (intrinsics.orthographic) camera.origin_depth=float(std::min(0.0,nearest_scene_depth)-1);
  const auto& lens=view.lens;
  if (lens.depth_of_field && view.clip_depth) {
    const double focal=core::length_to_pixels(lens.focal_length,core::LengthUnit::millimeters);
    const double pupil=focal/lens.f_stop;
    const double focus=core::length_to_pixels(lens.focus_distance,core::LengthUnit::centimeters);
    const double focus_plane=std::max(focal*1e-6,focus-focal);
    camera.focus_depth=float(focus);
    camera.lens_distance=float(focus_plane);
    camera.lens_radius=float(intrinsics.orthographic ? pupil/2 : pupil*focus/(2*focus_plane));
  }
  // The lens distortion its cards are redistorted with (spatial_lens), in artboard pixels.
  if (const auto distortion=core::camera_view_lens(view)) {
    const auto terms=distortion->terms();
    const double values[5]{terms.k1,terms.k2,terms.k3,terms.p1,terms.p2};
    for (unsigned n=0;n<5;++n) camera.lens_terms[n]=float(values[n]);
    camera.lens_focal=float(distortion->focal);
    camera.lens_centre[0]=float(distortion->center.x);camera.lens_centre[1]=float(distortion->center.y);
    camera.lens_rho_limit=float(core::lens_radial_domain(distortion->model,terms));
    camera.lens_ideal_limit=float(core::lens_ideal_limit(distortion->model,terms));
    camera.lens_model=unsigned(distortion->model);
  }
  return camera;
}
}
