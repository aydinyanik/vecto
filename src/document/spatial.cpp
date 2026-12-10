#include "vecto/core/spatial.hpp"
#include "vecto/core/transform_prefix.hpp"
#include <algorithm>
#include <numbers>

namespace vecto::core {
SpatialPoint SpatialMatrix::map(SpatialPoint p) const noexcept {
  return {m[0]*p.x+m[1]*p.y+m[2]*p.z+m[3],
          m[4]*p.x+m[5]*p.y+m[6]*p.z+m[7],
          m[8]*p.x+m[9]*p.y+m[10]*p.z+m[11]};
}
SpatialMatrix compose(SpatialMatrix a, SpatialMatrix b) noexcept {
  SpatialMatrix result;
  result.m.fill(0);
  for (unsigned r=0; r<4; ++r) for (unsigned c=0; c<4; ++c)
    for (unsigned k=0; k<4; ++k) result.m[r*4+c] += a.m[r*4+k]*b.m[k*4+c];
  return result;
}
SpatialMatrix spatial_matrix(AffineTransform a) noexcept {
  return {{a.a,a.c,0,a.tx, a.b,a.d,0,a.ty, 0,0,1,0, 0,0,0,1}};
}
namespace {
SpatialMatrix translation(double x, double y, double z) {
  SpatialMatrix m; m.m[3]=x; m.m[7]=y; m.m[11]=z; return m;
}
}
SpatialMatrix spatial_matrix(const TransformIntent& value) noexcept {
  if (!value.spatial.enabled) return spatial_matrix(affine_from(value));
  const auto& s = value.spatial;
  const double radians = std::numbers::pi / 180;
  const double x=s.rotation_x*radians, y=s.rotation_y*radians, z=value.rotation*radians;
  const double cx=std::cos(x), sx=std::sin(x), cy=std::cos(y), sy=std::sin(y);
  const double cz=std::cos(z), sz=std::sin(z);
  const SpatialMatrix rx{{1,0,0,0, 0,cx,-sx,0, 0,sx,cx,0, 0,0,0,1}};
  const SpatialMatrix ry{{cy,0,sy,0, 0,1,0,0, -sy,0,cy,0, 0,0,0,1}};
  const SpatialMatrix rz{{cz,-sz,0,0, sz,cz,0,0, 0,0,1,0, 0,0,0,1}};
  const SpatialMatrix scale{{value.scale.x,0,0,0, 0,value.scale.y,0,0, 0,0,s.scale_z,0, 0,0,0,1}};
  auto result = compose(translation(value.position.x,value.position.y,s.position_z),
      compose(rz, compose(ry, compose(rx, compose(scale,
          translation(-value.origin.x,-value.origin.y,-s.origin_z))))));
  if (value.affine) {
    // Exact XY shear compensation remains outside the authored Euler channels.
    auto plain=value; plain.affine.reset(); plain.animation_space.reset(); plain.prefixes.clear();
    plain.spatial.enabled=false;
    if (const auto inv=inverse(affine_from(plain))) {
      const auto& a=*value.affine;
      result=compose(spatial_matrix(compose(AffineTransform{a[0],a[1],a[2],a[3],a[4],a[5]},*inv)),result);
    } else {
      const auto& a=*value.affine;
      result=compose(spatial_matrix(AffineTransform{a[0],a[1],a[2],a[3],a[4],a[5]}),
          compose(translation(value.origin.x,value.origin.y,s.position_z),
          compose(ry,compose(rx,translation(-value.origin.x,-value.origin.y,-s.origin_z)))));
    }
  }
  return compose(spatial_matrix(transform_input_matrix(value)), result);
}
bool has_depth(const SpatialTransformIntent& depth) noexcept {
  return depth.position_z != 0.0 || depth.rotation_x != 0.0 || depth.rotation_y != 0.0 ||
      depth.scale_z != 1.0;
}
void add_depth(SpatialTransformIntent& total, const SpatialTransformIntent& step) noexcept {
  total.position_z += step.position_z;
  total.rotation_x += step.rotation_x;
  total.rotation_y += step.rotation_y;
  total.scale_z *= step.scale_z;
}
SpatialMatrix member_spatial(AffineTransform placement, const SpatialTransformIntent& depth) noexcept {
  if (!has_depth(depth)) return spatial_matrix(placement);
  auto transform = decompose(placement);
  if (!transform) return spatial_matrix(placement);
  transform->spatial = depth;
  transform->spatial.enabled = true;
  transform->spatial.origin_z = 0.0;
  return spatial_matrix(*transform);
}
std::optional<SpatialMatrix> inverse(SpatialMatrix value) noexcept {
  // Pivoted elimination handles shear and refuses singular inverse edits.
  SpatialMatrix result;
  for (unsigned c=0; c<4; ++c) {
    unsigned pivot=c;
    for (unsigned r=c+1; r<4; ++r)
      if (std::abs(value.m[r*4+c])>std::abs(value.m[pivot*4+c])) pivot=r;
    const double d=value.m[pivot*4+c];
    if (!std::isfinite(d) || std::abs(d)<1e-12) return {};
    for (unsigned k=0; k<4; ++k) {
      std::swap(value.m[c*4+k],value.m[pivot*4+k]);
      std::swap(result.m[c*4+k],result.m[pivot*4+k]);
    }
    for (unsigned k=0; k<4; ++k) { value.m[c*4+k]/=d; result.m[c*4+k]/=d; }
    for (unsigned r=0; r<4; ++r) if (r!=c) {
      const double factor=value.m[r*4+c];
      for (unsigned k=0; k<4; ++k) {
        value.m[r*4+k]-=factor*value.m[c*4+k];
        result.m[r*4+k]-=factor*result.m[c*4+k];
      }
    }
  }
  return result;
}
bool rigid(SpatialMatrix value) noexcept {
  for (unsigned c=0; c<3; ++c) for (unsigned d=0; d<3; ++d) {
    double dot{}; for (unsigned r=0; r<3; ++r) dot+=value.m[r*4+c]*value.m[r*4+d];
    if (!std::isfinite(dot) || std::abs(dot-(c==d?1.0:0.0))>1e-8) return false;
  }
  const auto& m=value.m;
  return m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8])>0;
}
const CameraIntent* camera_of(const Document& doc, const Uuid& id) noexcept {
  const auto* group=doc.find_group(id); return group && group->camera ? &*group->camera : nullptr;
}
CameraIntent* mutable_camera_of(Document& doc, const Uuid& id) noexcept {
  auto* group=doc.mutable_find<GroupIntent>(id); return group && group->camera ? &*group->camera : nullptr;
}
bool spatial_eligible(const Document& doc, const Uuid& id) noexcept {
  return doc.find_text(id) || doc.find_path(id) || doc.find_primitive(id) ||
      doc.raster.find_image(id) || doc.raster.find_paint_layer(id) || doc.find_group(id) || doc.find_instance(id) || doc.find_bend(id) ||
      doc.find_generate_modifier(id) || doc.find_boolean(id) || doc.find_blend(id) || doc.physics.find_physics_force(id) || doc.find_field(id) ||
      doc.splines_3d.find(id);
}
bool spatial_inherited(const Document& doc, const Uuid& id) noexcept {
  for (auto cursor=std::optional{id}; cursor; cursor=doc.parent_of(*cursor))
    if (const auto* object=doc.object_of(*cursor); object && object->transform.spatial.enabled) return true;
  return false;
}
std::optional<SpatialMatrix> spatial_world(const Document& doc, const Uuid& id) {
  // Each node's transform, its solved rig mapping and its Landmark depth (one allocation per call).
  struct Link final { const TransformIntent* transform; const AffineTransform* mapping; double depth; };
  std::vector<Link> chain;
  SpatialMatrix result;
  for (auto cursor=std::optional{id}; cursor; cursor=doc.parent_of(*cursor)) {
    const auto* object=doc.object_of(*cursor);
    if (!object || chain.size()>4096) return {};
    if (const auto* group=doc.find_group(*cursor); group && group->alembic_proxy) {
      // Each proxy stores its complete source-to-reference matrix. Stopping here
      // preserves inheritsXforms=false and avoids applying source ancestors twice.
      const auto placement=spatial_world(doc,group->alembic_proxy->reference);
      if (!placement) return {};
      result=compose(*placement,SpatialMatrix{group->alembic_proxy->held_matrix});
      break;
    }
    chain.push_back({&object->transform, doc.rig_mapping(*cursor), doc.rig_depth(*cursor)});
  }
  for (std::size_t i=chain.size(); i-->0;) {
    // A solved rig mapping is outermost in the node's input space (a Landmark tag's Z with it).
    if (chain[i].depth!=0) result=compose(result,translation(0,0,chain[i].depth));
    if (chain[i].mapping) result=compose(result,spatial_matrix(*chain[i].mapping));
    result=compose(result,spatial_matrix(*chain[i].transform));
  }
  return result;
}
std::optional<AnimationValue> camera_property_value(const Document& doc, const Uuid& id,
                                                  std::string_view property) noexcept {
  if (!spatial_eligible(doc,id)) return {};
  const auto* camera=camera_of(doc,id);
  const auto& spatial=doc.transform_of(id)->spatial;
  if (property==kSpatialEnabled) return camera ? std::nullopt : std::optional<AnimationValue>{spatial.enabled};
  if (const auto* spec=spatial_number(property)) {
    if (camera && spec->member==&SpatialTransformIntent::scale_z) return {};
    return spatial.*spec->member;
  }
  if (!camera) return {};
  if (property==kCameraProjection) return std::string(camera->projection==CameraProjection::perspective ? "perspective" : "orthographic");
  if (property==kCameraDepthOfField) return camera->depth_of_field;
  if (property==kCameraLensModel) return std::string(lens_model_id(camera->lens_model));
  if (property==kCameraBokeh)
    return std::string(camera->bokeh==CameraBokeh::aperture ? kCameraBokehAperture : kCameraBokehGaussian);
  if (const auto* spec=camera_number(property)) return camera->*spec->member;
  return {};
}
bool set_camera_property(Document& doc, const Uuid& id, std::string_view property,
                         const AnimationValue& value) noexcept {
  if (!camera_property_value(doc,id,property)) return false;
  if (property==kSpatialEnabled) {
    const auto* v=std::get_if<bool>(&value); if (!v) return false;
    doc.mutable_transform(id)->spatial.enabled=*v; return true;
  }
  if (const auto* spec=spatial_number(property)) {
    const auto* v=std::get_if<double>(&value);
    if (!v || !std::isfinite(*v) || *v<spec->minimum || *v>spec->maximum) return false;
    doc.mutable_transform(id)->spatial.*spec->member=*v; return true;
  }
  auto* camera=mutable_camera_of(doc,id);
  if (!camera) return false;
  auto candidate=*camera;
  if (property==kCameraProjection) {
    const auto* v=std::get_if<std::string>(&value);
    if (!v || (*v!="perspective" && *v!="orthographic")) return false;
    candidate.projection=*v=="perspective" ? CameraProjection::perspective : CameraProjection::orthographic;
  } else if (property==kCameraDepthOfField) {
    const auto* v=std::get_if<bool>(&value); if (!v) return false;
    candidate.depth_of_field=*v;
  } else if (property==kCameraLensModel) {
    const auto* v=std::get_if<std::string>(&value);
    const auto model=v ? lens_model_of_id(*v) : std::nullopt;
    if (!model) return false;
    candidate.lens_model=*model;
  } else if (property==kCameraBokeh) {
    const auto* v=std::get_if<std::string>(&value);
    if (!v || (*v!=kCameraBokehGaussian && *v!=kCameraBokehAperture)) return false;
    candidate.bokeh=*v==kCameraBokehAperture ? CameraBokeh::aperture : CameraBokeh::gaussian;
  } else if (const auto* spec=camera_number(property)) {
    const auto* v=std::get_if<double>(&value);
    if (!v || !std::isfinite(*v) || *v<spec->minimum || *v>spec->maximum) return false;
    // Whole-number lens values (Blades) take the nearest count, as a scrub passes through.
    candidate.*spec->member=spec->held ? std::round(*v) : *v;
  } else return false;
  if (!valid_camera(candidate)) return false;
  *camera=candidate; return true;
}
bool valid_camera_scene(const Document& doc, std::string* error) {
  const auto fail=[&](const char* message) { if (error) *error=message; return false; };
  for (const auto& group:doc.groups()) if (group.camera) {
    if (!valid_camera(*group.camera) || !group.transform.spatial.enabled || !group.children.empty() ||
        group.layout || group.filter_layer || group.recording || group.perspective || group.editorial || group.composition)
      return fail("Invalid camera: check lens, clipping range and hierarchy");
    const auto world=spatial_world(doc,group.id);
    if (!world || !rigid(*world)) return fail("Camera ancestry must have unit scale and no shear or reflection");
  }
  for (const auto& board:doc.artboards()) if (board.output_camera) {
    const auto* owner=doc.owning_artboard(*board.output_camera);
    if (!camera_of(doc,*board.output_camera) || !owner || owner->id!=board.id)
      return fail("Output camera must reference a camera in this artboard");
  }
  return true;
}
bool Document::set_output_camera(const Uuid& board_id, std::optional<Uuid> camera) {
  auto* board=mutable_find<ArtboardIntent>(board_id);
  // Artboards are not hierarchy nodes: effective_lock() would treat them as missing.
  if (!board || board->locks.contains(LockScope::full_branch)) return false;
  if (camera) {
    const auto* owner=owning_artboard(*camera);
    if (!camera_of(*this,*camera) || !owner || owner->id!=board_id) return false;
  }
  if (board->output_camera==camera) return true;
  board->output_camera=std::move(camera); mark_changed({board_id},true); return true;
}
CameraIntrinsics camera_intrinsics(const CameraView& view) noexcept {
  const auto& lens=view.lens;
  const double width=view.width, height=view.height;
  // Alembic's normalized screen window. Film offsets use a Y-up film gate;
  // Vecto's view coordinates are Y-down. Fit the complete gate to square pixels.
  const double squeeze=lens.lens_squeeze_ratio;
  const double aperture_y=squeeze*lens.vertical_aperture/lens.horizontal_aperture;
  double left=-(1+lens.overscan_left)*squeeze;
  double right=(1+lens.overscan_right)*squeeze;
  double top=(1+lens.overscan_top)*aperture_y;
  double bottom=-(1+lens.overscan_bottom)*aperture_y;
  const double aspect=width/height;
  if ((right-left)/(top-bottom)<aspect) {
    const double pad=((top-bottom)*aspect-(right-left))/2; left-=pad; right+=pad;
  } else {
    const double pad=((right-left)/aspect-(top-bottom))/2; bottom-=pad; top+=pad;
  }
  const double offset_x=2*lens.horizontal_film_offset*squeeze/lens.horizontal_aperture;
  const double offset_y=2*lens.vertical_film_offset/lens.horizontal_aperture;
  left+=offset_x; right+=offset_x; top+=offset_y; bottom+=offset_y;
  CameraIntrinsics result;
  result.cx=-width*left/(right-left); result.cy=height*top/(top-bottom);
  if (lens.projection==CameraProjection::orthographic) {
    const double unit=lens.orthographic_height/(2*lens.vertical_aperture/lens.horizontal_aperture);
    result.orthographic=true;
    result.fx=width/((right-left)*unit); result.fy=height/((top-bottom)*unit);
    return result;
  }
  const double tangent=lens.horizontal_aperture*10/(2*lens.focal_length);
  result.fx=width/((right-left)*tangent); result.fy=height/((top-bottom)*tangent);
  return result;
}
ProjectiveTransform CameraView::project(SpatialMatrix plane) const noexcept {
  const auto& m=plane.m;
  const auto [orthographic,fx,fy,cx,cy]=camera_intrinsics(*this);
  if (orthographic)
    return {{fx*m[0],fx*m[1],fx*m[3]+cx,
             fy*m[4],fy*m[5],fy*m[7]+cy, 0,0,1}};
  return {{fx*m[0]+cx*m[8],fx*m[1]+cx*m[9],fx*m[3]+cx*m[11],
           fy*m[4]+cy*m[8],fy*m[5]+cy*m[9],fy*m[7]+cy*m[11], m[8],m[9],m[11]}};
}
std::optional<CameraView> output_camera_view(const Document& doc, const ArtboardIntent& board,
                                            std::string* error) {
  CameraView result; result.width=board.width; result.height=board.height;
  if (!board.output_camera) {
    result.lens.projection=CameraProjection::orthographic;
    result.lens.orthographic_height=board.height;
    result.lens.horizontal_aperture=result.lens.vertical_aperture*board.width/board.height;
    result.world_to_view=translation(-board.width/2,-board.height/2,0);
    result.clip_depth=false;
    return result;
  }
  const auto* camera=camera_of(doc,*board.output_camera);
  const auto* owner=doc.owning_artboard(*board.output_camera);
  const auto world=spatial_world(doc,*board.output_camera);
  if (!camera || !valid_camera(*camera) || !owner || owner->id!=board.id || !world || !rigid(*world)) {
    if (error) *error="The assigned output camera has an invalid lens, reference or nonrigid ancestry";
    return {};
  }
  result.lens=*camera; result.world_to_view=*inverse(*world); return result;
}
bool copy_artboard_identity(Document& doc, const Uuid& source, const Uuid& copy,
                            std::span<const Uuid> roots, std::span<const Uuid> copies) {
  const auto* from = doc.find_artboard(source);
  const auto* to = doc.find_artboard(copy);
  if (!from || !to || roots.size() != copies.size()) return false;
  auto board = *to;
  board.batch_selected = false;
  for (auto& setting : board.render_settings) setting.batch_selected = false;
  board.editorial = from->editorial; board.markers = from->markers; board.output_camera.reset();
  board.visibility = from->visibility; board.locks = from->locks;  // a duplicate keeps the source's state
  if (from->output_camera) {
    // The camera's place below its root (child indices), followed in the root's copy.
    std::vector<std::size_t> path;
    auto node = *from->output_camera;
    for (auto parent = doc.parent_of(node); parent; node = *parent, parent = doc.parent_of(node)) {
      const auto* siblings = doc.children_of(*parent);
      if (!siblings) return false;
      path.push_back(static_cast<std::size_t>(std::ranges::find(*siblings, node) - siblings->begin()));
    }
    if (const auto root = std::ranges::find(roots, node); root != roots.end()) {
      auto mapped = copies[static_cast<std::size_t>(root - roots.begin())];
      for (auto index = path.rbegin(); index != path.rend() && !mapped.empty(); ++index) {
        const auto* children = doc.children_of(mapped);
        mapped = children && *index < children->size() ? (*children)[*index] : Uuid{};
      }
      if (!mapped.empty() && camera_of(doc, mapped)) board.output_camera = mapped;
    }
  }
  return doc.replace_artboard(std::move(board));
}
} // namespace vecto::core
