#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/camera_lens.hpp"
#include "layer_3d_evaluation.hpp"
#include "layer_3d_occurrences.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <numbers>
#include <unordered_map>

namespace vecto::core {
namespace {
double dot(SpatialPoint a, SpatialPoint b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
using Polygon = std::vector<SpatialPoint>;
// `outer` (optional) flags edge i -> i+1; edges created along the plane take `cut_outer`.
Polygon clipped(const Polygon& input, SpatialPoint normal, double d, bool positive,
                std::vector<bool>* outer=nullptr, bool cut_outer=true) {
  Polygon result;
  if (input.empty()) return result;
  std::vector<bool> incoming; // Flag of the edge arriving at each emitted vertex.
  auto previous=input.back(); double pd=dot(normal,previous)-d;
  bool pin=positive?pd>=0:pd<=0;
  for (std::size_t i=0;i<input.size();++i) {
    const auto point=input[i];
    const bool edge=!outer || (*outer)[(i+input.size()-1)%input.size()];
    const double distance=dot(normal,point)-d;
    const bool inside=positive?distance>=0:distance<=0;
    bool crossed{};
    // A vertex on the plane is already emitted; interpolating would duplicate it.
    if (inside!=pin && pd!=0 && distance!=0) {
      const double t=pd/(pd-distance);
      result.push_back({previous.x+(point.x-previous.x)*t,
          previous.y+(point.y-previous.y)*t,previous.z+(point.z-previous.z)*t});
      incoming.push_back(pin?edge:cut_outer); crossed=true;
    }
    if (inside) { result.push_back(point); incoming.push_back(pin||crossed?edge:cut_outer); }
    previous=point; pd=distance; pin=inside;
  }
  if (outer) {
    outer->assign(result.size(),true);
    for (std::size_t k=0;k<result.size();++k) (*outer)[k]=incoming[(k+1)%result.size()];
  }
  return result;
}
struct Fragment { std::size_t item; Polygon polygon; std::vector<bool> outer; };
// Newell normal over every vertex: clipped polygons may repeat or align their
// first vertices, so three-point normals are not robust. Length is twice the area.
SpatialPoint newell_normal(const Polygon& polygon) {
  SpatialPoint n{};
  for (std::size_t i=0;i<polygon.size();++i) {
    const auto a=polygon[i], b=polygon[(i+1)%polygon.size()];
    n.x+=(a.y-b.y)*(a.z+b.z); n.y+=(a.z-b.z)*(a.x+b.x); n.z+=(a.x-b.x)*(a.y+b.y);
  }
  return n;
}
// Zero-area fragments (edge-on cards, splitter slivers) cover no pixels.
bool degenerate(const Polygon& polygon) {
  if (polygon.size()<3) return true;
  double extent=1;
  for (const auto p:polygon) extent=std::max({extent,std::abs(p.x),std::abs(p.y),std::abs(p.z)});
  const auto n=newell_normal(polygon);
  return !(std::sqrt(dot(n,n))>1e-12*extent*extent);
}
// A BSP gives a per-pixel order, including intersections and partial alpha. It
// never uses centroid sorting or readback. Explicit work caps make failure visible.
bool order_fragments(std::vector<Fragment> input, std::vector<Fragment>& output,
                     bool orthographic, std::size_t& budget, unsigned depth=0) {
  std::erase_if(input,[](const Fragment& fragment) { return degenerate(fragment.polygon); });
  if (input.empty()) return true;
  if (depth>256 || input.size()>32768 || budget>32768) return false;
  const auto& splitter=input[input.size()/2].polygon;
  auto normal=newell_normal(splitter);
  const double length=std::sqrt(dot(normal,normal));
  normal={normal.x/length,normal.y/length,normal.z/length};
  SpatialPoint centroid{};
  for (const auto p:splitter) { centroid.x+=p.x; centroid.y+=p.y; centroid.z+=p.z; }
  const double d=dot(normal,centroid)/static_cast<double>(splitter.size());
  const double epsilon=1e-7*std::max(1.0,std::abs(d));
  std::vector<Fragment> front, back, coplanar;
  for (auto& fragment:input) {
    bool positive{},negative{};
    for (const auto p:fragment.polygon) {
      const double distance=dot(normal,p)-d;
      positive|=distance>epsilon; negative|=distance<-epsilon;
    }
    if (positive && negative) {
      // Depth splits are interior seams: blur must not spill across them twice.
      auto front_outer=fragment.outer, back_outer=fragment.outer;
      auto front_polygon=clipped(fragment.polygon,normal,d,true,&front_outer,false);
      auto back_polygon=clipped(fragment.polygon,normal,d,false,&back_outer,false);
      front.push_back({fragment.item,std::move(front_polygon),std::move(front_outer)});
      back.push_back({fragment.item,std::move(back_polygon),std::move(back_outer)}); ++budget;
    } else if (positive) front.push_back(std::move(fragment));
    else if (negative) back.push_back(std::move(fragment));
    else coplanar.push_back(std::move(fragment));
  }
  const bool eye_positive=orthographic ? normal.z<0 : d<0;
  if (!order_fragments(eye_positive?std::move(back):std::move(front),output,orthographic,budget,depth+1)) return false;
  for (auto& fragment:coplanar) output.push_back(std::move(fragment));
  return order_fragments(eye_positive?std::move(front):std::move(back),output,orthographic,budget,depth+1);
}
ProjectiveTransform screen_projection(const SpatialCard& card) {
  auto identity=SpatialMatrix{};
  identity.m[11]=1;
  return card.camera.project(identity);
}
std::optional<Point> screen_point(const SpatialCard& card, SpatialPoint point,
                                 const ProjectiveTransform& projection) {
  auto projected=projection;
  const auto& p=projection.coefficients;
  const double depth=card.camera.lens.projection==CameraProjection::orthographic?1:point.z;
  projected.coefficients[2]=p[0]*point.x+p[2]*depth;
  projected.coefficients[5]=p[4]*point.y+p[5]*depth;
  projected.coefficients[8]=depth;
  const auto pixel=projected.map({});
  return pixel ? std::optional{transform_point(card.board_to_world,*pixel)} : std::nullopt;
}
// Entrance-pupil diameter is focal length / f-number. Lens millimeters and
// centimeters must use the same logical-pixel metric as the spatial transforms.
std::optional<SpatialDepthOfField> card_depth_of_field(const SpatialCard& card) {
  const auto& lens=card.camera.lens;
  const auto inverse_projection=card.source_world_to_output_world.inverted();
  if (!lens.depth_of_field || !card.camera.clip_depth ||
      card.clipped_polygon.empty() || !inverse_projection) return {};
  const auto& g=inverse_projection->coefficients;
  const auto& v=card.source_world_to_view.m;
  SpatialDepthOfField result;
  result.denominator={g[6],g[7],g[8]};
  for (std::size_t c=0;c<3;++c) result.numerator[c]=v[8]*g[c]+v[9]*g[3+c]+v[11]*g[6+c];
  result.focus=length_to_pixels(lens.focus_distance,LengthUnit::centimeters);
  result.perspective=lens.projection==CameraProjection::perspective;
  const auto& b=card.board_to_world;
  const double board_scale=std::sqrt(std::abs(b.a*b.d-b.b*b.c));
  const double pixels=card.camera.project({}).coefficients[4];
  const double focal=length_to_pixels(lens.focal_length,LengthUnit::millimeters);
  const double pupil=focal/lens.f_stop;
  const double focus_plane=std::max(focal*1e-6,result.focus-focal);
  result.scale=pupil*pixels*board_scale/focus_plane;
  double near_depth=std::numeric_limits<double>::infinity(), far_depth=-near_depth;
  result.minimum=near_depth;
  for (const auto p:card.clipped_polygon) {
    const double blur=result.scale*std::abs(p.z-result.focus)/(result.perspective?p.z:1.0);
    result.minimum=std::min(result.minimum,blur); result.maximum=std::max(result.maximum,blur);
    near_depth=std::min(near_depth,p.z); far_depth=std::max(far_depth,p.z);
  }
  if (result.focus>=near_depth && result.focus<=far_depth) result.minimum=0;
  if (!std::isfinite(result.maximum) || !(result.maximum>0)) return {};
  return result;
}
Rect screen_bounds(const SpatialCard& card) {
  double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
  const auto projection=screen_projection(card);
  for (const auto p:card.clipped_polygon) if (const auto q=screen_point(card,p,projection)) {
    left=std::min(left,q->x);right=std::max(right,q->x);top=std::min(top,q->y);bottom=std::max(bottom,q->y);
  }
  return std::isfinite(left) ? Rect{left,top,right-left,bottom-top} : Rect{};
}
void project_card(DrawItem& item, std::shared_ptr<SpatialCard> card) {
  item.spatial_card=card;
  card->clipped_polygon.clear(); card->depth_of_field.reset();
  const auto& camera=card->camera;
  card->source_world_to_output_world=compose(projective(card->board_to_world),camera.project(card->source_world_to_view));
  const auto r=card->source_visual_bounds.empty()?card->source_bounds:card->source_visual_bounds;
  for (const auto p:{Point{r.x,r.y},Point{r.x+r.width,r.y},Point{r.x+r.width,r.y+r.height},Point{r.x,r.y+r.height}})
    card->clipped_polygon.push_back(card->source_world_to_view.map({p.x,p.y,0}));
  if (camera.clip_depth) {
    card->clipped_polygon=clipped(card->clipped_polygon,{0,0,1},camera.near_depth(),true);
    card->clipped_polygon=clipped(card->clipped_polygon,{0,0,1},camera.far_depth(),false);
  }
  if (!card->source_world_to_output_world.inverted()) card->clipped_polygon.clear();
  item.transformed_bounds=item.visual_bounds=screen_bounds(*card);
  card->depth_of_field=card_depth_of_field(*card);
  if (card->depth_of_field && !item.visual_bounds.empty()) {
    const double halo=3*kDepthOfFieldSigma*card->depth_of_field->maximum;
    auto& v=item.visual_bounds; v={v.x-halo,v.y-halo,v.width+2*halo,v.height+2*halo};
  }
  // Redistorted pixels can lie outside the ideal projection: culling and damage cover both.
  if (card->lens && !item.visual_bounds.empty()) {
    const auto v=item.visual_bounds, d=card->lens->distorted_bounds(v);
    if (!d.empty()) {
      const double left=std::min(v.x,d.x), top=std::min(v.y,d.y);
      item.visual_bounds={left,top,std::max(v.x+v.width,d.x+d.width)-left,std::max(v.y+v.height,d.y+d.height)-top};
    }
  }
}
std::optional<std::string> order_spatial_scene(EvaluatedScene&, std::optional<std::string> warning = {}, bool preserve_scopes = false);
}
void restore_spatial_sources(EvaluatedScene& scene) {
  // Items are usually shared with retained publications: detach only when an
  // item is projected, since editing copies every draw item.
  if (std::ranges::any_of(scene.items.view(),[](const DrawItem& item) {
        return item.spatial_card || (item.particle_batch && item.particle_batch->source);
      })) {
    auto& items=scene.items.edit();
    for (auto& item:items) restore_particle_batch(item);
    for (auto& item:items) if (item.spatial_card) {
      item.transformed_bounds=item.spatial_card->source_bounds;
      item.visual_bounds=item.spatial_card->source_visual_bounds;
      item.spatial_card.reset();
    }
  }
  for (auto& scope:scene.paint_scopes) {
    scope.particle_clip_projection.reset();
    scope.depth_ordered_card=false;
  }
  scene.spatial_runs.clear();
  scene.output_cameras.clear();
}
void expose_spatial_sources(EvaluatedScene& scene, Rect source) {
  if (!(source.width>0) || !(source.height>0)) return;
  for (auto& board:scene.artboards) {
    const auto to_world=affine_from(board.transform);
    const auto to_board=inverse(to_world);
    if (!to_board) continue;
    // The board-space box of the board and the source; the board's origin moves so its rectangle starts there
    // (world = to_world(p) for every board-space p of the old rectangle stays the same point).
    double left=0,top=0,right=board.width,bottom=board.height;
    for (const Point corner:{Point{source.x,source.y},Point{source.x+source.width,source.y},
                             Point{source.x,source.y+source.height},Point{source.x+source.width,source.y+source.height}}) {
      const auto p=transform_point(*to_board,corner);
      left=std::min(left,p.x); right=std::max(right,p.x); top=std::min(top,p.y); bottom=std::max(bottom,p.y);
    }
    // origin' = origin - (left, top) maps board point q to to_world(q + (left, top)).
    board.transform.origin={board.transform.origin.x-left,board.transform.origin.y-top};
    const auto shifted=affine_from(board.transform);
    board.width=right-left; board.height=bottom-top;
    const Point corners[4]{{0,0},{board.width,0},{board.width,board.height},{0,board.height}};
    double x0=1e300,y0=1e300,x1=-1e300,y1=-1e300;
    for (unsigned i=0;i<4;++i) {
      board.world_quad[i]=transform_point(shifted,corners[i]);
      x0=std::min(x0,board.world_quad[i].x); x1=std::max(x1,board.world_quad[i].x);
      y0=std::min(y0,board.world_quad[i].y); y1=std::max(y1,board.world_quad[i].y);
    }
    board.world_bounds={x0,y0,x1-x0,y1-y0};
  }
}
std::optional<std::string> project_spatial_scene(const Document& doc, EvaluatedScene& scene) {
  prepare_layer_3d_scopes(doc, scene);
  std::optional<std::string> warning;
  struct BoardCamera { std::optional<CameraView> view; std::shared_ptr<const SpatialLens> lens; };
  std::unordered_map<Uuid,BoardCamera> cameras;
  scene.output_cameras.clear();
  bool any{};
  // A flat scene has nothing to project. Find the first item that is projected by reading
  // the list: asking for write access copies a list that a snapshot or the item spare holds.
  const auto projected = [&](const DrawItem& item) {
    if (item.particle_batch && !item.particle_batch->poses.empty()) return true;
    if (item.particle_instance && !item.particle_pose) return false;
    return item.particle_pose != nullptr || evaluated_item_spatial(doc, item);
  };
  const auto& published = scene.items.view();
  const auto first = std::ranges::find_if(published, projected);
  if (first == published.end()) return warning;
  const auto start = static_cast<std::size_t>(first - published.begin());
  auto& items = scene.items.edit();
  for (std::size_t index = start; index < items.size(); ++index) {
    auto& item = items[index];
    if (project_spatial_particle_batch(doc,item)) continue; // camera-facing batch, depth-sorted internally
    if (item.particle_instance && !item.particle_pose) continue; // Native/physical XY.
    if (!item.particle_pose && !evaluated_item_spatial(doc, item)) continue;
    any=true;
    const auto* board=doc.find_artboard(item.artboard_owner);
    const auto flat=item.particle_pose ? std::optional{AffineTransform{}} : std::optional{item.world_matrix};
    const auto spatial=item.particle_pose ? std::optional{SpatialMatrix{}} : evaluated_item_placement(doc,item);
    const auto inv=flat?inverse(*flat):std::nullopt;
    auto card=std::make_shared<SpatialCard>();
    card->source_bounds=item.transformed_bounds; card->source_visual_bounds=item.visual_bounds;
    item.spatial_card=card;
    item.transformed_bounds=item.visual_bounds={};
    // Visibility is resolved in the source hierarchy before combining it with
    // native artwork visibility. A source Visible may override a Hidden ancestor.
    if (const auto* proxy=alembic_ancestor(doc,item.owner); proxy && !proxy->held_visible) {
      card->source_visible=false; continue;
    }
    if (!board || !inv || !spatial) continue; // Singular plane is a stable empty projection.
    auto [found,inserted]=cameras.try_emplace(board->id);
    if (inserted) {
      std::string error;
      found->second.view=output_camera_view(doc,*board,&error);
      if (!found->second.view) warning=std::move(error);
      else {
        found->second.lens=spatial_lens(*found->second.view,affine_from(board->transform));
        if (board->output_camera)
          scene.output_cameras.emplace_back(board->id,std::make_shared<const CameraView>(*found->second.view));
      }
    }
    const auto& camera=found->second.view;
    if (!camera) continue;
    card->camera=*camera; card->board_to_world=affine_from(board->transform); card->lens=found->second.lens;
    card->source_world_to_view=item.particle_pose
        ? particle_source_to_view(*item.particle_pose,*camera)
        : compose(camera->world_to_view,compose(*spatial,spatial_matrix(*inv)));
    project_card(item,std::move(card));
  }
  if (!any) return warning;
  return order_spatial_scene(scene,std::move(warning), !doc.layers_3d.all().empty());
}
std::optional<std::string> reproject_spatial_scene(EvaluatedScene& scene, const EditorCameraView& view) {
  // A free editor view carries no lens (navigation strips it); one that still has one applies it,
  // once for the board (every card of view.artboard shares its placement).
  if (scene.layers_3d) {
    auto publication = std::make_shared<Layer3DScene>(*scene.layers_3d);
    const auto update = [&](auto& program) {
      for (auto& command : program) if (command.particles && command.particles->artboard == view.artboard) {
        auto frame = std::make_shared<Particle3DFrame>(*command.particles);
        // The disposable editor view is static: particle motion blur keeps only particle motion.
        frame->camera = view.camera; frame->shutter_cameras = {view.camera, view.camera};
        command.particles = std::move(frame);
      }
    };
    update(publication->outer_program);
    for (auto& layer : publication->layers) update(layer.body_program);
    scene.layers_3d = std::move(publication);
  }
  std::optional<std::shared_ptr<const SpatialLens>> lens;
  for (auto& item:scene.items) {
    if (item.particle_batch && item.particle_batch->source && item.artboard_owner==view.artboard) {
      (void)project_particle_batch(item,view.camera,affine_from(item.particle_batch->artboard_transform));
      continue;
    }
    if (!item.spatial_card || !item.spatial_card->source_visible || item.artboard_owner!=view.artboard) continue;
    const auto to_board=inverse(item.spatial_card->camera.world_to_view);
    if (!to_board) continue;
    auto card=std::make_shared<SpatialCard>(*item.spatial_card);
    card->source_world_to_view=item.particle_pose
        ? particle_source_to_view(*item.particle_pose,view.camera)
        : compose(view.camera.world_to_view,compose(*to_board,card->source_world_to_view));
    card->camera=view.camera;
    if (!lens) lens=spatial_lens(view.camera,card->board_to_world);
    card->lens=*lens;
    project_card(item,std::move(card));
  }
  return order_spatial_scene(scene, {}, bool(scene.layers_3d));
}
namespace {
// Whether paint scope `scope` draws a 3D particle system. Its image covers the camera frame on the
// board: no item bounds describe it, and a free view's reprojection leaves that frame in place.
bool draws_particles(const EvaluatedScene& scene, std::size_t scope) {
  if (!scene.layers_3d) return false;
  const auto contains = [&](const auto& program) {
    for (std::size_t i = 0; i < program.size(); ++i)
      if (program[i].operation == Layer3DPaintOperation::enter_scope && program[i].index == scope)
        for (auto child = i + 1; child < std::min<std::size_t>(program[i].matching, program.size()); ++child)
          if (program[child].operation == Layer3DPaintOperation::draw_particles) return true;
    return false;
  };
  return contains(scene.layers_3d->outer_program) ||
      std::ranges::any_of(scene.layers_3d->layers, [&](const auto& layer) { return contains(layer.body_program); });
}
void promote_spatial_composites(EvaluatedScene& scene) {
  // FilterLayer evaluation already promotes the complete scope program when it
  // emits a filter. All spatial cards need the same isolation without a filter.
  if (!scene.paint_scopes.empty() || std::ranges::none_of(scene.items.view(),[](const auto& item) {
        return bool(item.spatial_card);
      })) return;
  std::unordered_map<Uuid,std::size_t> previous;
  for (std::size_t index=0;index<scene.items.size();++index) {
    const auto& composites=scene.items.view()[index].composite_scopes;
    for (std::size_t depth=0;depth<composites.size();++depth) {
      const auto& composite=composites[depth];
      if (composite.opacity==1 && composite.blend_mode==BlendMode::pass_through &&
          !composite.clip && !composite.shape_clip) continue;
      if (const auto found=previous.find(composite.object);found!=previous.end()) {
        auto& scope=scene.paint_scopes[found->second];
        if (scope.end==index && scope.opacity==composite.opacity && scope.blend_mode==composite.blend_mode &&
            scope.linear_blend==composite.linear_blend &&
            scope.clip==composite.clip && scope.clip_to_world==composite.clip_to_world && scope.shape_clip==composite.shape_clip) {
          scope.end=index+1; continue;
        }
      }
      EvaluatedPaintScope scope;
      scope.owner=composite.object; scope.begin=index; scope.end=index+1; scope.order=depth;
      scope.opacity=composite.opacity; scope.blend_mode=composite.blend_mode; scope.linear_blend=composite.linear_blend;
      scope.clip=composite.clip; scope.clip_to_world=composite.clip_to_world; scope.shape_clip=composite.shape_clip;
      previous[composite.object]=scene.paint_scopes.size();
      scene.paint_scopes.push_back(std::move(scope));
    }
  }
  std::ranges::sort(scene.paint_scopes,[](const auto& a,const auto& b) {
    if (a.begin!=b.begin) return a.begin<b.begin;
    if (a.end!=b.end) return a.end>b.end;
    return a.order<b.order;
  });
}
struct ParticlePlaneDepth { std::size_t item; double depth; unsigned side{}; };
// Parallel particle planes cannot intersect. Preserve the BSP's stable partitions,
// midpoint splitter and coplanar tolerance using two compact scratch arrays,
// rather than repeatedly allocating/moving polygon containers at every level.
bool order_particle_planes(const EvaluatedScene& scene, std::span<ParticlePlaneDepth> input,
    std::span<ParticlePlaneDepth> scratch, std::vector<std::size_t>& output,
    bool orthographic, unsigned depth=0) {
  if (input.empty()) return true;
  if (depth>256 || input.size()>32768) return false;
  const auto& splitter=scene.items[input[input.size()/2].item].spatial_card->clipped_polygon;
  auto normal=newell_normal(splitter);
  const double length=std::sqrt(dot(normal,normal));
  normal={normal.x/length,normal.y/length,normal.z/length};
  SpatialPoint centroid{};
  for (const auto p:splitter) { centroid.x+=p.x; centroid.y+=p.y; centroid.z+=p.z; }
  const double d=dot(normal,centroid)/static_cast<double>(splitter.size());
  const double epsilon=1e-7*std::max(1.0,std::abs(d));
  const bool eye_positive=orthographic?normal.z<0:d<0;
  std::size_t far{},coplanar{};
  for (auto& plane:input) {
    bool positive{},negative{};
    const auto classify=[&](SpatialPoint p) {
      const double distance=dot(normal,p)-d;
      positive|=distance>epsilon; negative|=distance<-epsilon;
    };
    if (normal.x==0 && normal.y==0 && std::isfinite(plane.depth)) classify({0,0,plane.depth});
    else for (const auto p:scene.items[plane.item].spatial_card->clipped_polygon) classify(p);
    if (positive && negative) return false; // Numerical/near-plane split: use the general BSP.
    plane.side=positive?(eye_positive?2:0):negative?(eye_positive?0:2):1;
    far+=plane.side==0; coplanar+=plane.side==1;
  }
  std::array<std::size_t,3> next{0,far,far+coplanar};
  for (const auto& plane:input) scratch[next[plane.side]++]=plane;
  if (!order_particle_planes(scene,scratch.first(far),input.first(far),output,orthographic,depth+1)) return false;
  for (std::size_t i=far;i<far+coplanar;++i) output.push_back(scratch[i].item);
  return order_particle_planes(scene,scratch.subspan(far+coplanar),input.subspan(far+coplanar),output,orthographic,depth+1);
}
std::optional<std::vector<std::size_t>> parallel_particle_order(
    const EvaluatedScene& scene, const SpatialRun& run) {
  std::vector<ParticlePlaneDepth> planes;
  planes.reserve(run.end-run.begin);
  for (std::size_t i=run.begin;i<run.end;++i) {
    const auto& item=scene.items[i];
    if (!item.particle_instance || !item.particle_pose || item.particle_pose->orientation==ParticleOrientation::world) return {};
    const auto& polygon=item.spatial_card->clipped_polygon;
    if (polygon.size()<3 || item.visual_bounds.empty() || degenerate(polygon)) continue;
    // Rigid camera cancellation can leave tiny residuals. Retain the exact BSP
    // classifier for those planes instead of assuming the normal is exactly Z.
    const bool constant_depth=std::ranges::all_of(polygon,[&](auto p) { return p.z==polygon.front().z; });
    planes.push_back({i,constant_depth?polygon.front().z:std::numeric_limits<double>::quiet_NaN()});
  }
  std::vector<ParticlePlaneDepth> scratch(planes.size());
  std::vector<std::size_t> ordered; ordered.reserve(planes.size());
  if (!order_particle_planes(scene,planes,scratch,ordered,
      scene.items[run.begin].spatial_card->camera.lens.projection==CameraProjection::orthographic)) return {};
  return ordered;
}
std::optional<std::string> order_spatial_scene(EvaluatedScene& scene, std::optional<std::string> warning, bool preserve_scopes) {
  scene.spatial_runs.clear();
  promote_spatial_composites(scene);
  // Pass-through Groups are not depth barriers. Real isolation/effects/masks are.
  if (!preserve_scopes) std::erase_if(scene.paint_scopes,[](const auto& scope) {
    return !scope.filter_layer && scope.opacity==1 && scope.blend_mode==BlendMode::pass_through && !scope.clip && !scope.shape_clip;
  });
  for (std::size_t index=0;index<scene.paint_scopes.size();++index) {
    auto& scope=scene.paint_scopes[index];
    scope.particle_clip_projection.reset();
    // Object blending isolates its appearance, not its position in the 3D run.
    // Multi-item, ancestor, filter and mask scopes retain their ordered boundary.
    scope.depth_ordered_card=!scope.filter_layer && !scope.clip && !scope.shape_clip &&
        scope.end==scope.begin+1 && scope.begin<scene.items.size() &&
        scene.items[scope.begin].spatial_card && scene.items[scope.begin].owner==scope.owner;
    if ((scope.clip || scope.shape_clip) && scope.begin<scene.items.size()) {
      const auto& item=scene.items.view()[scope.begin];
      if (item.particle_pose && item.spatial_card && std::ranges::any_of(item.composite_scopes,[&](const auto& composite) {
            return composite.object==scope.owner && composite.particle_source_plane;
          })) scope.particle_clip_projection=item.spatial_card->source_world_to_output_world;
    }
    Rect bounds{}; bool first=true;
    for (std::size_t i=scope.begin;i<scope.end && i<scene.items.size();++i) {
      const auto b=scene.items[i].visual_bounds;
      if (b.empty()) continue;
      bounds=first?b:united(bounds,b); first=false;
    }
    // A particle scope keeps its evaluated bounds (camera frame and FX extent) besides its items'.
    if (draws_particles(scene,index)) {
      scope.input_bounds=first?scope.input_bounds:united(bounds,scope.input_bounds);
      scope.visual_bounds=first?scope.visual_bounds:united(bounds,scope.visual_bounds);
    } else scope.input_bounds=scope.visual_bounds=bounds;
  }
  std::vector<std::size_t> boundaries;
  boundaries.reserve(scene.paint_scopes.size()*2+1);
  boundaries.push_back(scene.items.size());
  for (const auto& scope:scene.paint_scopes) {
    if (scope.depth_ordered_card) continue;
    boundaries.push_back(scope.begin); boundaries.push_back(scope.end);
  }
  std::ranges::sort(boundaries);
  boundaries.erase(std::unique(boundaries.begin(),boundaries.end()),boundaries.end());
  std::size_t boundary_index{};
  for (std::size_t begin=0;begin<scene.items.size();) {
    if (!scene.items[begin].spatial_card) { ++begin; continue; }
    SpatialRun run; run.begin=begin; run.end=begin+1;
    while (boundary_index<boundaries.size() && boundaries[boundary_index]<=begin) ++boundary_index;
    const auto boundary=boundary_index<boundaries.size()?boundaries[boundary_index]:scene.items.size();
    while (run.end<boundary && scene.items[run.end].spatial_card &&
           scene.items[run.end].artboard_owner==scene.items[begin].artboard_owner) ++run.end;
    const auto append_fragment=[&](std::size_t item, const Polygon& polygon, const std::vector<bool>* outer=nullptr) {
      SpatialFragment projected{item,{},{}};
      projected.polygon.reserve(polygon.size());
      const auto& card=*scene.items[item].spatial_card;
      const auto projection=screen_projection(card);
      for (const auto p:polygon) if (const auto q=screen_point(card,p,projection)) projected.polygon.push_back(*q);
      projected.outer_edges=outer && projected.polygon.size()==polygon.size()
          ? *outer : std::vector<bool>(projected.polygon.size(),true);
      if (projected.polygon.size()>=3) run.fragments.push_back(std::move(projected));
    };
    if (const auto parallel=parallel_particle_order(scene,run)) {
      run.fragments.reserve(parallel->size());
      for (const auto item:*parallel) append_fragment(item,scene.items[item].spatial_card->clipped_polygon);
    } else {
      std::vector<Fragment> fragments,ordered;
      for (std::size_t i=begin;i<run.end;++i) {
        const auto& polygon=scene.items[i].spatial_card->clipped_polygon;
        if (polygon.size()>=3 && !scene.items[i].visual_bounds.empty())
          fragments.push_back({i,polygon,std::vector<bool>(polygon.size(),true)});
      }
      std::size_t budget=fragments.size();
      if (!order_fragments(std::move(fragments),ordered,
          scene.items[begin].spatial_card->camera.lens.projection==CameraProjection::orthographic,budget))
        warning="3D composition exceeded its bounded fragment budget; simplify this spatial scope";
      else for (const auto& fragment:ordered) append_fragment(fragment.item,fragment.polygon,&fragment.outer);
    }
    scene.spatial_runs.push_back(std::move(run)); begin=scene.spatial_runs.back().end;
  }
  scene.full_redraw=true; scene.dirty_item_indices.clear();
  return warning;
}
}
double spatial_blur_diameter(const SpatialDepthOfField& dof, Point p) noexcept {
  const auto affine=[&](const std::array<double,3>& c) { return c[0]*p.x+c[1]*p.y+c[2]; };
  const double denominator=affine(dof.denominator);
  if (denominator==0) return dof.maximum;
  const double depth=affine(dof.numerator)/denominator;
  // Beyond the horizon the extended plane is behind the lens: use the widest blur.
  if (dof.perspective && !(depth>0)) return dof.maximum;
  const double blur=dof.scale*std::abs(depth-dof.focus)/(dof.perspective?depth:1.0);
  return std::isfinite(blur) ? std::clamp(blur,dof.minimum,dof.maximum) : dof.maximum;
}
std::vector<Point> spatial_fragment_clip(const SpatialFragment& fragment, double outset) {
  const auto& p=fragment.polygon;
  const auto n=p.size();
  if (n<3 || fragment.outer_edges.size()!=n || !(outset>0)) return p;
  double area{};
  for (std::size_t i=0;i<n;++i) area+=p[i].x*p[(i+1)%n].y-p[(i+1)%n].x*p[i].y;
  const double side=area<0?-1.0:1.0;
  struct Line { Point origin, direction; };
  std::vector<Line> lines(n);
  for (std::size_t i=0;i<n;++i) {
    const auto a=p[i], b=p[(i+1)%n];
    const Point direction{b.x-a.x,b.y-a.y};
    const double length=std::hypot(direction.x,direction.y);
    const double offset=fragment.outer_edges[i] && length>0 ? outset/length : 0;
    lines[i]={{a.x+side*direction.y*offset,a.y-side*direction.x*offset},direction};
  }
  std::vector<Point> result; result.reserve(n*2);
  for (std::size_t i=0;i<n;++i) {
    const auto& in=lines[(i+n-1)%n]; const auto& out=lines[i];
    const double cross=in.direction.x*out.direction.y-in.direction.y*out.direction.x;
    const double scale=std::hypot(in.direction.x,in.direction.y)*std::hypot(out.direction.x,out.direction.y);
    if (std::abs(cross)<=1e-9*scale) {
      // Collinear edges: keep both offset endpoints instead of an unstable miter.
      const auto& end=p[i];
      result.push_back({end.x+in.origin.x-p[(i+n-1)%n].x,end.y+in.origin.y-p[(i+n-1)%n].y});
      result.push_back(out.origin);
      continue;
    }
    const double t=((out.origin.x-in.origin.x)*out.direction.y-(out.origin.y-in.origin.y)*out.direction.x)/cross;
    // A separate statement keeps the products unfused, so FMA targets (Windows x86-64-v3)
    // land the corners on the same coordinates as other builds.
    const Point along{in.direction.x*t,in.direction.y*t};
    result.push_back({in.origin.x+along.x,in.origin.y+along.y});
  }
  return result;
}
std::optional<Point> spatial_unproject(const DrawItem& item, Point world) noexcept {
  if (!item.spatial_card) return world;
  const auto& card=*item.spatial_card;
  // The plate shows the redistorted card: undo the lens first (none: outside its domain).
  if (card.lens) {
    const auto ideal=card.lens->undistort(world);
    if (!ideal) return {};
    world=*ideal;
  }
  const auto inv=card.source_world_to_output_world.inverted();
  const auto source=inv?inv->map(world):std::nullopt;
  if (!source) return {};
  const auto view=card.source_world_to_view.map({source->x,source->y,0});
  if (card.camera.clip_depth && (view.z<card.camera.near_depth() || view.z>card.camera.far_depth())) return {};
  return source;
}
std::vector<const DrawItem*> hit_order(const EvaluatedScene& scene, Point world) {
  const auto inside=[&](const std::vector<Point>& polygon, const DrawItem& item) {
    Point at=world;
    if (item.spatial_card && item.spatial_card->lens) {
      const auto ideal=item.spatial_card->lens->undistort(world);
      if (!ideal) return false;
      at=*ideal;
    }
    bool result{};
    for (std::size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++) {
      const auto a=polygon[i], b=polygon[j];
      if ((a.y>at.y)!=(b.y>at.y) && at.x<(b.x-a.x)*(at.y-a.y)/(b.y-a.y)+a.x) result=!result;
    }
    return result;
  };
  std::vector<const DrawItem*> result; result.reserve(scene.items.size());
  auto run=scene.spatial_runs.rbegin();
  for (std::size_t i=scene.items.size();i>0;) {
    --i;
    while (run!=scene.spatial_runs.rend() && run->begin>i) ++run;
    if (run==scene.spatial_runs.rend() || run->end!=i+1) { result.push_back(&scene.items[i]); continue; }
    // Fragments are back to front; the frontmost one under the point wins its item. Their polygons
    // are ideal: a lens-distorted card is hit where it shows (each card's own lens undone).
    std::vector<bool> taken(run->end-run->begin);
    for (auto fragment=run->fragments.rbegin();fragment!=run->fragments.rend();++fragment)
      if (!taken[fragment->item-run->begin] && inside(fragment->polygon,scene.items[fragment->item])) {
        taken[fragment->item-run->begin]=true; result.push_back(&scene.items[fragment->item]);
      }
    // Stroke tolerance may reach just outside a fragment; keep the rest in paint order.
    for (std::size_t j=run->end;j>run->begin;--j) if (!taken[j-1-run->begin]) result.push_back(&scene.items[j-1]);
    i=run->begin;
  }
  return result;
}
bool spatial_contains(const DrawItem& item, Point world) noexcept {
  return spatial_unproject(item,world).has_value();
}
} // namespace vecto::core
