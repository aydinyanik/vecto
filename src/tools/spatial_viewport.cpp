#include "vecto/core/particle_output.hpp"
#include "vecto/core/parametric_3d.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/camera_lens.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

namespace vecto::core {
namespace {
SpatialPoint add(SpatialPoint a, SpatialPoint b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
SpatialPoint sub(SpatialPoint a, SpatialPoint b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
SpatialPoint mul(SpatialPoint a, double s) { return {a.x*s,a.y*s,a.z*s}; }
double dot(SpatialPoint a, SpatialPoint b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
SpatialPoint cross(SpatialPoint a, SpatialPoint b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
SpatialPoint unit(SpatialPoint a) { return mul(a,1/std::max(1e-12,std::sqrt(dot(a,a)))); }
constexpr std::array<SpatialPoint,3> axes{{{1,0,0},{0,1,0},{0,0,1}}};
constexpr std::array<std::array<unsigned,2>,3> plane_axes{{{0,1},{0,2},{1,2}}};
std::array<SpatialPoint,8> corners(const SpatialBounds& b) {
  std::array<SpatialPoint,8> result;
  for (unsigned i=0;i<8;++i) result[i]={i&1?b.maximum.x:b.minimum.x,
      i&2?b.maximum.y:b.minimum.y,i&4?b.maximum.z:b.minimum.z};
  return result;
}
bool in_quad(const std::array<Point,4>& q, Point p) {
  double positive{},negative{};
  for (unsigned i=0;i<4;++i) {
    const auto a=q[i],b=q[(i+1)%4];
    const double c=(b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x);
    positive=std::max(positive,c); negative=std::min(negative,c);
  }
  return (positive>1e-6 || negative<-1e-6) && (positive<1e-6 || negative>-1e-6);
}
double distance_to_line(Point p, Point a, Point b) {
  const double dx=b.x-a.x,dy=b.y-a.y,d=dx*dx+dy*dy;
  const double t=d>0?std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/d,0.,1.):0;
  return std::hypot(p.x-a.x-t*dx,p.y-a.y-t*dy);
}
}
SpatialPoint SpatialBounds::center() const noexcept { return mul(add(minimum,maximum),.5); }
std::optional<SpatialBounds> spatial_selection_bounds(const Document& doc, const EvaluatedScene& scene,
    const Uuid& board_id, std::span<const Uuid> selection) {
  const auto* board=doc.find_artboard(board_id);
  if (!board) return {};
  std::unordered_set<std::string> selected,found;
  for (const auto& id:selection) selected.insert(id.text());
  const auto root=[&](Uuid id)->std::optional<Uuid> {
    for (auto cursor=std::optional{id};cursor;cursor=doc.parent_of(*cursor))
      if (selected.contains(cursor->text())) return cursor;
    return {};
  };
  std::optional<SpatialBounds> result;
  const auto include=[&](SpatialPoint p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
    if (!result) result=SpatialBounds{p,p};
    auto& b=*result;
    b.minimum={std::min(b.minimum.x,p.x),std::min(b.minimum.y,p.y),std::min(b.minimum.z,p.z)};
    b.maximum={std::max(b.maximum.x,p.x),std::max(b.maximum.y,p.y),std::max(b.maximum.z,p.z)};
  };
  const auto include_rect=[&](Rect r, SpatialMatrix m) {
    for (const auto p:{Point{r.x,r.y},Point{r.x+r.width,r.y},
        Point{r.x+r.width,r.y+r.height},Point{r.x,r.y+r.height}}) include(m.map({p.x,p.y,0}));
  };
  if(scene.layers_3d) for(const auto& layer:scene.layers_3d->layers) {
    if(layer.key.artboard!=board_id)continue;
    for(const auto& participant:layer.participants) {
      if(participant.id.kind!=Layer3DParticipantKind::gltf_mesh)continue;
      for(const auto index:participant.items) {
        const auto& item=scene.items[index];
        const auto* frame=item.image_pixels ? dynamic_cast<const GltfFrame*>(item.image_pixels->external.get()) : nullptr;
        if(!frame || !frame->pose)continue;
        for(std::size_t node=0;node<frame->source->nodes.size();++node) {
          if(!frame->source->nodes[node].mesh || !gltf_scene_node(*frame,node) ||
              (node<frame->node_visibility.size() && !frame->node_visibility[node]))continue;
          auto selected_root=root(item.owner);
          if(!selected_root) for(const auto& group:doc.groups()) {
            if(!group.gltf_proxy || group.gltf_proxy->reference!=frame->owner)continue;
            if(!root(group.id))continue;
            for(auto ancestor=std::optional{node};ancestor;ancestor=frame->source->nodes[*ancestor].parent)
              if(*ancestor==group.gltf_proxy->node) {selected_root=root(group.id);break;}
            if(selected_root)break;
          }
          if(!selected_root)continue;
          const auto bounds=gltf_node_bounds(*frame->source,*frame->pose,node);
          const auto placement=compose(participant.artboard_from_local,gltf_node_placement(*frame,node));
          if(bounds.valid)for(unsigned corner=0;corner<8;++corner)include(placement.map({
              corner&1?bounds.maximum[0]:bounds.minimum[0],corner&2?bounds.maximum[1]:bounds.minimum[1],
              corner&4?bounds.maximum[2]:bounds.minimum[2]}));
          found.insert(selected_root->text());
        }
      }
    }
  }
  // 3-D particle systems: their emitters' birth volumes. Positions stay on the GPU.
  const auto include_particles=[&](const auto& program) {
    for (const auto& command:program) {
      if (command.operation!=Layer3DPaintOperation::draw_particles || !command.particles ||
          command.particles->artboard!=board_id) continue;
      const auto owner=root(command.particles->owner);
      if (!owner) continue;
      if (const auto& splats=command.particles->splats) {
        // Gaussian Splats: the robust bounds through the object placement (3.1).
        const auto& settings=splats->settings;
        const auto world=spatial_world(doc,command.particles->owner);
        if (!world) continue;
        const SpatialBounds box{{settings.robust_minimum[0],settings.robust_minimum[1],settings.robust_minimum[2]},
                                {settings.robust_maximum[0],settings.robust_maximum[1],settings.robust_maximum[2]}};
        for (const auto& corner:corners(box)) include(world->map(corner));
        found.insert(owner->text());
        continue;
      }
      for (const auto& id:command.particles->emitters) {
        const auto* group=doc.find_group(id);
        const auto world=spatial_world(doc,id);
        if (!group || !group->particles_3d || !world || !doc.enabled_of(id).value_or(true)) continue;
        const auto& e=*group->particles_3d;
        SpatialPoint half{};
        switch (e.emitter_shape) {
          case Particle3DEmitterShape::line: half={e.width/2,0,0}; break;
          case Particle3DEmitterShape::rectangle: half={e.width/2,e.height/2,0}; break;
          case Particle3DEmitterShape::disc: half={e.radius,e.radius,0}; break;
          case Particle3DEmitterShape::sphere: half={e.radius,e.radius,e.radius}; break;
          case Particle3DEmitterShape::box: half={e.width/2,e.height/2,e.depth/2}; break;
          default: break;
        }
        for (const auto& corner:corners({{-half.x,-half.y,-half.z},half})) include(world->map(corner));
      }
      found.insert(owner->text());
    }
  };
  if (scene.layers_3d) {
    include_particles(scene.layers_3d->outer_program);
    for (const auto& layer:scene.layers_3d->layers) include_particles(layer.body_program);
  }
  const auto board_inverse=inverse(affine_from(board->transform));
  for (const auto& item:scene.items) {
    if (item.artboard_owner!=board_id) continue;
    const auto owner=root(item.owner);
    if (!owner) continue;
    if(item.image_pixels && dynamic_cast<const GltfFrame*>(item.image_pixels->external.get()) && found.contains(owner->text()))continue;
    if (spatial_particle_batch(item)) {
      for (const auto& position:item.particle_batch->positions) include(position);
    } else if (item.spatial_card) {
      const auto& card=*item.spatial_card;
      const auto inv=inverse(card.camera.world_to_view);
      if (!inv) continue;
      const auto artboard_from_source = compose(*inv, card.source_world_to_view);
      if (item.parametric_3d) {
        const auto half = parametric_3d_half_extents(*item.parametric_3d);
        const SpatialBounds box{{-half[0], -half[1], -half[2]}, {half[0], half[1], half[2]}};
        const auto placement = compose(artboard_from_source, spatial_matrix(item.world_matrix));
        for (const auto& corner : corners(box)) include(placement.map(corner));
      } else {
        include_rect(card.source_visual_bounds.empty() ? card.source_bounds : card.source_visual_bounds,
                     artboard_from_source);
      }
    } else if (board_inverse) include_rect(item.visual_bounds,spatial_matrix(*board_inverse));
    found.insert(owner->text());
  }
  // Consumed sources and empty groups still have authoritative manipulation proxies.
  for (const auto& proxy:scene.manipulation_proxies) {
    if (!selected.contains(proxy.owner.text()) || found.contains(proxy.owner.text())) continue;
    const auto* owner_board=doc.owning_artboard(proxy.owner);
    if (!owner_board || owner_board->id!=board_id) continue;
    if (const auto world=spatial_world(doc,proxy.owner)) include_rect(proxy.local_bounds,*world);
  }
  return result;
}
std::optional<Point> project_spatial_point(const CameraView& view, SpatialPoint p) noexcept {
  const auto local=view.world_to_view.map(p);
  if (view.clip_depth && (local.z<view.near_depth() || local.z>view.far_depth())) return {};
  SpatialMatrix plane; plane.m[3]=local.x; plane.m[7]=local.y; plane.m[11]=local.z;
  return view.project(plane).map({});
}
std::optional<Point> project_spatial_view_point(const CameraView& view, SpatialPoint p) noexcept {
  const auto ideal=project_spatial_point(view,p);
  if (!ideal) return {};
  const auto lens=camera_view_lens(view);
  if (!lens) return ideal;
  // The renderer draws only the invertible domain (camera_lens.hpp SpatialLens): nothing lands
  // where an ideal point beyond it would fold to.
  const double x=(ideal->x-lens->center.x)/lens->focal,y=(ideal->y-lens->center.y)/lens->focal;
  if (!(std::hypot(x,y)<tracking_lens_ideal_limit(*lens))) return {};
  return tracking_lens_distort(*lens,*ideal);
}
std::optional<Point> spatial_view_ideal_point(const CameraView& view, Point drawn) noexcept {
  const auto lens=camera_view_lens(view);
  return lens?tracking_lens_undistort(*lens,drawn):std::optional{drawn};
}
std::optional<std::array<Point,4>> spatial_card_outline(const CameraView& view, const SpatialMatrix& world, Rect b,
                                                       const AffineTransform& board_to_world) noexcept {
  std::array<Point,4> corners{};
  const std::array<Point,4> local{Point{b.x,b.y},{b.x+b.width,b.y},{b.x+b.width,b.y+b.height},{b.x,b.y+b.height}};
  for (std::size_t i=0;i<4;++i) {
    const auto at=project_spatial_view_point(view,world.map({local[i].x,local[i].y,0}));
    if (!at) return {};
    corners[i]=transform_point(board_to_world,*at);
  }
  return corners;
}
CameraView frame_spatial_bounds(CameraView view, const SpatialBounds& bounds, double padding, bool preserve_lens) noexcept {
  // Disposable views use a neutral lens; locked camera navigation keeps its film gate and DOF.
  const auto projection=view.lens.projection;
  if (!preserve_lens) { view.lens=CameraIntent{}; view.lens.projection=projection; view.lens.depth_of_field=false; }
  view.clip_depth=true;
  const auto center=bounds.center();
  auto rotation=view.world_to_view;
  rotation.m[3]=rotation.m[7]=rotation.m[11]=0;
  double ex=1,ey=1,ez=1;
  for (const auto p:corners(bounds)) {
    const auto q=rotation.map(sub(p,center));
    ex=std::max(ex,std::abs(q.x)); ey=std::max(ey,std::abs(q.y)); ez=std::max(ez,std::abs(q.z));
  }
  SpatialMatrix unit_plane; unit_plane.m[11]=1;
  auto coefficients=view.project(unit_plane).coefficients;
  double center_x=(view.width*.5-coefficients[2])/coefficients[0];
  double center_y=(view.height*.5-coefficients[5])/coefficients[4];
  double depth=ez+std::max(1.,view.near_depth()*2);
  if (projection==CameraProjection::orthographic) {
    // Axis views need enough eye distance to orbit their entire bounds, even a
    // flat card. Orthographic framing scale is independent of this distance.
    depth=std::hypot(ex,ey,ez)+std::max(1.,view.near_depth()*2);
    view.lens.orthographic_height*=std::max(2*ex*coefficients[0]*padding/view.width,
        2*ey*coefficients[4]*padding/view.height);
    coefficients=view.project(unit_plane).coefficients;
    center_x=(view.width*.5-coefficients[2])/coefficients[0];
    center_y=(view.height*.5-coefficients[5])/coefficients[4];
  } else {
    for (const auto p:corners(bounds)) {
      const auto q=rotation.map(sub(p,center));
      depth=std::max({depth,2*std::abs(q.x-center_x*q.z)*coefficients[0]*padding/view.width-q.z,
          2*std::abs(q.y-center_y*q.z)*coefficients[4]*padding/view.height-q.z});
    }
    center_x*=depth; center_y*=depth;
  }
  if (!preserve_lens) view.lens.far_clip=std::max(view.lens.far_clip,(depth+ez+1)/length_to_pixels(1,LengthUnit::centimeters));
  const auto local=rotation.map(center);
  rotation.m[3]=center_x-local.x; rotation.m[7]=center_y-local.y; rotation.m[11]=depth-local.z;
  view.world_to_view=rotation;
  return view;
}
CameraView orient_spatial_view(CameraView view, SpatialPoint pivot, SpatialPoint outward) noexcept {
  const auto z=unit(mul(outward,-1));
  const auto down=std::abs(z.y)>.99?SpatialPoint{0,0,z.y>0?-1.:1.}:SpatialPoint{0,1,0};
  const auto x=unit(cross(down,z)),y=cross(z,x);
  const auto previous=view.world_to_view.map(pivot);
  const double depth=std::max(previous.z,view.near_depth()*2+1);
  view.world_to_view={{x.x,x.y,x.z,previous.x-dot(x,pivot),
      y.x,y.y,y.z,previous.y-dot(y,pivot),z.x,z.y,z.z,depth-dot(z,pivot),0,0,0,1}};
  view.lens.projection=CameraProjection::orthographic;
  view.lens.depth_of_field=false;
  return view;
}
ViewOrientationGizmo make_view_orientation_gizmo(const CameraView& view, Point center) noexcept {
  ViewOrientationGizmo gizmo; gizmo.center=center;
  auto rotation=view.world_to_view; rotation.m[3]=rotation.m[7]=rotation.m[11]=0;
  for (unsigned side=0;side<6;++side) {
    const unsigned axis=side/2;
    const auto normal=mul(axes[axis],side%2?-1.:1.);
    const auto p=rotation.map(normal);
    gizmo.axes[side]={{center.x+38*p.x,center.y+38*p.y},normal,p.z,axis,side%2==0};
  }
  std::ranges::sort(gizmo.axes,[](const auto& a,const auto& b) { return a.depth>b.depth; });
  for (unsigned i=0;i<gizmo.controls.size();++i) gizmo.controls[i]={center.x+42,center.y+74+36*i};
  return gizmo;
}
std::optional<SpatialPoint> hit_view_orientation_gizmo(const ViewOrientationGizmo& gizmo, Point p) noexcept {
  for (auto i=gizmo.axes.rbegin();i!=gizmo.axes.rend();++i) {
    if (std::hypot(p.x-i->center.x,p.y-i->center.y)<=(i->positive?12:10)) return i->normal;
  }
  return {};
}
SpatialViewControl hit_spatial_view_control(const ViewOrientationGizmo& gizmo, Point p) noexcept {
  const auto count=std::min<std::size_t>(gizmo.control_count,gizmo.controls.size());
  for (unsigned i=0;i<count;++i)
    if (std::hypot(p.x-gizmo.controls[i].x,p.y-gizmo.controls[i].y)<=15)
      return static_cast<SpatialViewControl>(i+1);
  return SpatialViewControl::none;
}
SpatialFrame spatial_local_frame(const SpatialMatrix& world) noexcept {
  const SpatialPoint x{world.m[0],world.m[4],world.m[8]},y{world.m[1],world.m[5],world.m[9]},z{world.m[2],world.m[6],world.m[10]};
  if (!(dot(x,x)>1e-24)) return kSpatialWorldFrame;
  const auto u=unit(x);
  const auto rest=sub(y,mul(u,dot(u,y)));
  if (!(dot(rest,rest)>1e-24)) return kSpatialWorldFrame;
  const auto v=unit(rest);
  const auto w=cross(u,v);
  return {u,v,dot(w,z)<0?mul(w,-1.):w};
}
std::optional<SpatialMoveGizmo> make_spatial_move_gizmo(const CameraView& view, SpatialPoint pivot,
    AffineTransform board_to_world, const CanvasProjection& projection, SpatialGizmoMode mode,
    const SpatialFrame& frame) noexcept {
  // Drawn through the view's lens like the artwork it moves (project_spatial_view_point).
  const auto pixel=project_spatial_view_point(view,pivot);
  if (!pixel) return {};
  const auto screen=[&](Point p) { return projection.world_to_view(transform_point(board_to_world,p)); };
  SpatialMoveGizmo result; result.mode=mode; result.origin=screen(*pixel);
  const auto local=view.world_to_view.map(pivot);
  SpatialMatrix plane; plane.m[11]=local.z;
  const auto c=view.project(plane).coefficients;
  const double scale=std::hypot(board_to_world.a,board_to_world.b)*projection.scale;
  const double length=82/std::max(1e-9,std::abs(c[0]/c[8])*scale);
  for (unsigned i=0;i<3;++i) {
    const auto end=project_spatial_view_point(view,add(pivot,mul(frame[i],length)));
    result.axes[i]=end?screen(*end):result.origin;
    result.visible[i]=end && std::hypot(result.axes[i].x-result.origin.x,result.axes[i].y-result.origin.y)>12;
  }
  for (unsigned i=0;i<3;++i) {
    const auto u=result.axes[plane_axes[i][0]],v=result.axes[plane_axes[i][1]],o=result.origin;
    unsigned k{};
    for (const Point uv:std::array<Point,4>{{{.19,.19},{.38,.19},{.38,.38},{.19,.38}}})
      result.planes[i][k++]={o.x+(u.x-o.x)*uv.x+(v.x-o.x)*uv.y,o.y+(u.y-o.y)*uv.x+(v.y-o.y)*uv.y};
  }
  // Scale handles end the axes of the Scale gizmo; with every handle shown they sit inside the
  // rotation rings on the move arrows.
  const bool scale_only=mode==SpatialGizmoMode::scale;
  for (unsigned i=0;i<3;++i) {
    const auto o=result.origin,end=result.axes[i];
    const double at=scale_only?1.:.56;
    result.scales[i]={o.x+(end.x-o.x)*at,o.y+(end.y-o.y)*at};
  }
  // Rotation rings: ring i lies in the plane normal to axis i. Its parameter runs from the
  // next axis towards the one after (Y to Z, Z to X, X to Y), the way a positive turn moves.
  // Without the move arrows (Rotate) they take the arrows' room.
  const double ring_fraction=mode==SpatialGizmoMode::rotate?.9:.72;
  const double ring_radius=length*ring_fraction;
  const double pivot_depth=local.z;
  constexpr unsigned segments=SpatialMoveGizmo::kRingSegments;
  for (unsigned i=0;i<3;++i) {
    const auto u=frame[(i+1)%3],v=frame[(i+2)%3];
    double area{};
    for (unsigned k=0;k<segments;++k) {
      const double t=2*std::numbers::pi*k/segments;
      const auto point=add(pivot,add(mul(u,ring_radius*std::cos(t)),mul(v,ring_radius*std::sin(t))));
      const auto drawn=project_spatial_view_point(view,point);
      result.rings[i][k]=drawn?screen(*drawn):result.origin;
      result.ring_front[i][k]=drawn && view.world_to_view.map(point).z-pivot_depth<=ring_radius*.02;
    }
    for (unsigned k=0;k<segments;++k) {
      const auto a=result.rings[i][k],b=result.rings[i][(k+1)%segments];
      area+=(a.x-result.origin.x)*(b.y-result.origin.y)-(b.x-result.origin.x)*(a.y-result.origin.y);
    }
    // A ring seen nearly edge-on reads as a line over the arrows: it is neither drawn nor hit.
    const double radius=82*ring_fraction;
    if (std::abs(area)/2<std::numbers::pi*radius*radius*.12) result.ring_front[i].fill(false);
  }
  result.view_ring=mode==SpatialGizmoMode::rotate?90:96;
  result.scale_ring=mode==SpatialGizmoMode::scale?100:110;
  return result;
}
unsigned hit_spatial_move_gizmo(const SpatialMoveGizmo& gizmo, Point p) noexcept {
  const bool all=gizmo.mode==SpatialGizmoMode::all;
  const bool moves=all || gizmo.mode==SpatialGizmoMode::move;
  const bool rotates=all || gizmo.mode==SpatialGizmoMode::rotate;
  const bool scales=all || gizmo.mode==SpatialGizmoMode::scale;
  const double center=std::hypot(p.x-gizmo.origin.x,p.y-gizmo.origin.y);
  if (moves && center<8) return kSpatialMoveFree;
  if (scales)
    for (unsigned i=0;i<3;++i)
      if (gizmo.visible[i] && std::hypot(p.x-gizmo.scales[i].x,p.y-gizmo.scales[i].y)<7) return kSpatialScaleAxis+i;
  // The Scale gizmo's axis lines scale along their axis, as its end handles do.
  if (moves || gizmo.mode==SpatialGizmoMode::scale)
    for (unsigned i=0;i<3;++i)
      if (gizmo.visible[i] && distance_to_line(p,gizmo.origin,gizmo.axes[i])<7) return moves?i+1:kSpatialScaleAxis+i;
  if (rotates) {
    unsigned ring{};
    double nearest=5;
    constexpr unsigned segments=SpatialMoveGizmo::kRingSegments;
    for (unsigned i=0;i<3;++i) for (unsigned k=0;k<segments;++k) {
      const unsigned next=(k+1)%segments;
      if (!gizmo.ring_front[i][k] || !gizmo.ring_front[i][next]) continue;
      const double distance=distance_to_line(p,gizmo.rings[i][k],gizmo.rings[i][next]);
      if (distance<nearest) { nearest=distance; ring=kSpatialRotateAxis+i; }
    }
    if (ring) return ring;
  }
  if (moves || gizmo.mode==SpatialGizmoMode::scale)
    for (unsigned i=0;i<3;++i) if (in_quad(gizmo.planes[i],p)) return moves?i+4:kSpatialScalePlane+i;
  if (rotates && std::abs(center-gizmo.view_ring)<5) return kSpatialRotateView;
  if (scales && std::abs(center-gizmo.scale_ring)<5) return kSpatialScaleUniform;
  return 0;
}
SpatialPoint spatial_view_forward(const CameraView& view) noexcept {
  const auto to_board=inverse(view.world_to_view);
  if (!to_board) return {0,0,1};
  return unit(sub(to_board->map({0,0,1}),to_board->map({})));
}
double spatial_rotation_screen_turn(const CameraView& view, SpatialPoint pivot, SpatialPoint axis,
    AffineTransform board_to_world, const CanvasProjection& projection) noexcept {
  // The signed area of a projected circle about the axis, traversed the positive way.
  const auto a=unit(axis);
  const auto helper=std::abs(a.x)<.9?SpatialPoint{1,0,0}:SpatialPoint{0,1,0};
  const auto u=unit(cross(helper,a)),v=cross(a,u);
  const auto screen=[&](SpatialPoint p)->std::optional<Point> {
    const auto drawn=project_spatial_view_point(view,p);
    if (!drawn) return {};
    return projection.world_to_view(transform_point(board_to_world,*drawn));
  };
  const auto center=screen(pivot);
  if (!center) return 1;
  // The sign does not depend on the circle's size; a small one stays in front of the camera.
  constexpr double radius=8;
  constexpr unsigned count=16;
  double area{};
  std::optional<Point> previous;
  for (unsigned k=0;k<=count;++k) {
    const double t=2*std::numbers::pi*(k%count)/count;
    const auto point=screen(add(pivot,add(mul(u,radius*std::cos(t)),mul(v,radius*std::sin(t)))));
    if (!point) return 1;
    if (previous) area+=(previous->x-center->x)*(point->y-center->y)-(point->x-center->x)*(previous->y-center->y);
    previous=point;
  }
  return area<0?-1.:1.;
}
SpatialMatrix spatial_axis_rotation(SpatialPoint axis, double radians) noexcept {
  const auto a=unit(axis);
  const double c=std::cos(radians),s=std::sin(radians),t=1-c;
  return {{t*a.x*a.x+c,t*a.x*a.y-s*a.z,t*a.x*a.z+s*a.y,0,
           t*a.x*a.y+s*a.z,t*a.y*a.y+c,t*a.y*a.z-s*a.x,0,
           t*a.x*a.z-s*a.y,t*a.y*a.z+s*a.x,t*a.z*a.z+c,0,
           0,0,0,1}};
}
std::optional<SpatialPoint> spatial_move_delta(const CameraView& view, SpatialPoint pivot,
    unsigned handle, Point start, Point current, const SpatialFrame& frame) noexcept {
  if (!handle || handle>7) return {};
  const auto to_board=inverse(view.world_to_view);
  if (!to_board) return {};
  SpatialMatrix plane; plane.m[11]=1;
  const auto c=view.project(plane).coefficients;
  const auto sample=[&](Point drawn)->std::optional<SpatialPoint> {
    // The pointer is over lens-drawn artwork: its ray is that of the ideal pixel.
    const auto pixel=spatial_view_ideal_point(view,drawn);
    if (!pixel) return {};
    const double x=(pixel->x-c[2])/c[0],y=(pixel->y-c[5])/c[4];
    const bool ortho=view.lens.projection==CameraProjection::orthographic;
    const auto origin=to_board->map(ortho?SpatialPoint{x,y,0}:SpatialPoint{});
    const auto direction=unit(sub(to_board->map({x,y,1}),origin));
    if (handle<=3) {
      const auto axis=frame[handle-1],w=sub(origin,pivot);
      const double cosine=dot(axis,direction),denominator=1-cosine*cosine;
      if (denominator<1e-5) return {};
      return mul(axis,(dot(axis,w)-cosine*dot(direction,w))/denominator);
    }
    const auto normal=handle==7?unit(sub(to_board->map({0,0,1}),to_board->map({}))):
        frame[handle==4?2:handle==5?1:0];
    const double denominator=dot(direction,normal);
    if (std::abs(denominator)<1e-5) return {};
    return add(origin,mul(direction,dot(sub(pivot,origin),normal)/denominator));
  };
  const auto a=sample(start),b=sample(current);
  return a && b?std::optional{sub(*b,*a)}:std::nullopt;
}
} // namespace vecto::core
