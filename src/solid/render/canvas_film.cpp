#include "vecto/core/particles_3d_frame.hpp"
#include "canvas_film.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::solid {
namespace {
core::Rect unite(core::Rect a,core::Rect b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  const auto x=std::min(a.x,b.x),y=std::min(a.y,b.y);
  return {x,y,std::max(a.x+a.width,b.x+b.width)-x,std::max(a.y+a.height,b.y+b.height)-y};
}
core::Rect expand_scope(core::Rect bounds,const core::EvaluatedPaintScope& scope) {
  if (bounds.empty() || scope.filters.empty()) return bounds;
  // Retain the evaluator's conservative support around the newly projected body.
  const auto& in=scope.input_bounds;
  const auto& out=scope.visual_bounds;
  const auto left=std::max(0.,in.x-out.x),top=std::max(0.,in.y-out.y);
  return {bounds.x-left,bounds.y-top,
      bounds.width+left+std::max(0.,out.x+out.width-in.x-in.width),
      bounds.height+top+std::max(0.,out.y+out.height-in.y-in.height)};
}
}
std::optional<core::Rect> canvas_layer_bounds(const core::EvaluatedScene& scene,
    const core::Layer3DScope& scope,const SolidGatherCollection& gathers,
    const core::CameraView& camera,core::AffineTransform board_to_world) {
  const auto& gather=gathers.at(scope.key);
  core::Rect bounds;
  if (!gather.objects.empty() || !gather.catchers.empty() || !gather.cards.empty()) {
    const auto projected=projected_solid_bounds(gather,camera);
    if (!projected) return std::nullopt;
    bounds=core::transformed_bounds(*projected,board_to_world);
  }
  for (const auto index:gather.artwork_items) bounds=unite(bounds,scene.items[index].visual_bounds);
  for (const auto& command:scope.body_program) {
    // The GPU emitter's support can cross the mesh crop. Its bounded camera
    // image participates at this body position, so retain the viewport extent.
    // A Gaussian Splat capture always draws, though it has no simulation runs.
    if (command.operation==core::Layer3DPaintOperation::draw_particles && command.particles &&
        (!command.particles->runs.empty() || command.particles->splats)) return std::nullopt;
    if (command.operation==core::Layer3DPaintOperation::draw_layer) {
      const auto& child=scene.layers_3d->layers.at(command.index);
      auto child_bounds=canvas_layer_bounds(scene,child,gathers,camera,board_to_world);
      if (!child_bounds) return std::nullopt;
      if (child.boundary_scope<scene.paint_scopes.size())
        *child_bounds=expand_scope(*child_bounds,scene.paint_scopes[child.boundary_scope]);
      bounds=unite(bounds,*child_bounds);
    }
  }
  // Internal isolation/filter scopes act before the body is published. Applying
  // their support to the union is conservative even for overlapping paint scopes.
  for (const auto& command:scope.body_program)
    if (command.operation==core::Layer3DPaintOperation::leave_scope)
      bounds=expand_scope(bounds,scene.paint_scopes.at(command.index));
  return bounds;
}
CanvasFilm crop_canvas_film(std::optional<core::Rect> bounds,core::Rect viewport,
    FilmMapping full,unsigned width,unsigned height) {
  if (!width || !height || viewport.empty()) return {};
  unsigned x{},y{},right=width,bottom=height;
  if (bounds) {
    if (bounds->empty()) bounds=core::Rect{viewport.x-viewport.width,viewport.y-viewport.height,1,1};
    const auto edge=[](double value,unsigned limit) {
      return unsigned(std::clamp(value,0.,double(limit)));
    };
    x=edge(std::floor((bounds->x-viewport.x)/viewport.width*width)-8,width);
    y=edge(std::floor((bounds->y-viewport.y)/viewport.height*height)-8,height);
    right=edge(std::ceil((bounds->x+bounds->width-viewport.x)/viewport.width*width)+8,width);
    bottom=edge(std::ceil((bounds->y+bounds->height-viewport.y)/viewport.height*height)+8,height);
  }
  // Empty/offscreen children still need a completed transparent body for their
  // parent's composition dependency. One viewport pixel is sufficient, and its
  // camera ray cannot hit the offscreen bounds. Never retain the obsolete body.
  if (right<=x || bottom<=y) {x=0;y=0;right=1;bottom=1;}
  return place_canvas_film(x,y,right-x,bottom-y,viewport,full,width,height);
}
CanvasFilm place_canvas_film(unsigned x,unsigned y,unsigned w,unsigned h,core::Rect viewport,
    FilmMapping full,unsigned width,unsigned height) {
  if (!width || !height || viewport.empty() || !w || !h) return {};
  w=std::min(w,width);h=std::min(h,height);x=std::min(x,width-w);y=std::min(y,height-h);
  const double u=double(x)/width,v=double(y)/height;
  const double sx=double(w)/width,sy=double(h)/height;
  return {x,y,w,h,
      {viewport.x+u*viewport.width,viewport.y+v*viewport.height,sx*viewport.width,sy*viewport.height},
      {full.xx*sx,full.xy*sy,full.x0+full.xx*u+full.xy*v,
       full.yx*sx,full.yy*sy,full.y0+full.yx*u+full.yy*v}};
}
}
