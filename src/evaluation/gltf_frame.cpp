#include "shader_graph_resolve.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "material_field_map.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/gltf_hierarchy.hpp"
#include "vecto/core/gltf_time_map.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
namespace vecto::core {
namespace { std::atomic<GltfOfflineRenderer> offline{};std::atomic<GltfFramePoller> poller{};std::atomic<GltfFrameReady> ready{};std::atomic<bool> pending{}; }
bool same_gltf_frame(const GltfFrame& a,const GltfFrame& b) {
  return a.source==b.source && a.surface_materials==b.surface_materials && a.node_visibility==b.node_visibility && a.settings==b.settings && (a.settings.clip<0 || a.seconds==b.seconds) && a.width==b.width && a.height==b.height &&
    a.native_camera==b.native_camera && a.camera_world==b.camera_world && a.projection==b.projection && a.near_plane==b.near_plane && a.far_plane==b.far_plane &&
    a.environment_preset==b.environment_preset && a.environment_rotation==b.environment_rotation &&
    a.dicing_rate==b.dicing_rate;
}
void set_gltf_frame_ready(GltfFrameReady value) noexcept {ready.store(value);}
bool gltf_frame_ready(const ImagePixels& pixels) {
  if(!pixels.status.empty() || !pixels.external)return true;
  const auto* frame=dynamic_cast<const GltfFrame*>(pixels.external.get());
  if(!frame)return true;
  const auto query=ready.load();return query && query(*frame);
}
bool gltf_frame_paints_meshes(const ImagePixels& pixels) {
  const auto* frame=dynamic_cast<const GltfFrame*>(pixels.external.get());
  if (!frame || !frame->source || !frame->pose) return true; // Preserve source diagnostics.
  for (std::size_t node=0;node<frame->source->nodes.size();++node) {
    const auto mesh=frame->source->nodes[node].mesh;
    if (mesh && !frame->source->meshes[*mesh].primitives.empty() && gltf_scene_node(*frame,node) &&
        (node>=frame->node_visibility.size() || frame->node_visibility[node])) return true;
  }
  return false;
}
void set_gltf_frames_pending(bool value) noexcept {pending.store(value);}
bool gltf_frames_pending() noexcept {return pending.load();}
void set_gltf_frame_poller(GltfFramePoller value) noexcept {poller.store(value);}
std::vector<GltfFrameUpdate> poll_gltf_frames(std::span<const Uuid> owners) {if(const auto call=poller.load())return call(owners);return {};}
bool gltf_rendering_available() noexcept {return offline.load()!=nullptr;}
void set_gltf_offline_renderer(GltfOfflineRenderer value) noexcept {offline.store(value);}
std::shared_ptr<const ImagePixels> GltfFrame::cpu_pixels() const {
  if(const auto render=offline.load())return render(*this);
  throw std::runtime_error("glTF rendering is unavailable in this build");
}
std::shared_ptr<const ImagePixels> gltf_frame_sample(const Document& document,const ImageIntent& image,double time,const EvalContext* context,std::shared_ptr<MaterialFieldMapCache>* cache) {
  auto pixels=std::make_shared<ImagePixels>();pixels->interpretation="glTF linear-sRGB reference";
  if(!image.gltf || !image.gltf_source) {pixels->status="glTF source is unavailable; use Update or Relink";return pixels;}
  try {
    auto frame=std::make_shared<GltfFrame>();frame->owner=image.id;frame->source=image.gltf_source;
    frame->node_visibility=gltf_node_visibility(document,image);
    frame->surface_materials.resize(frame->source->nodes.size());
    for(const auto& group:document.groups())if(group.gltf_proxy && group.gltf_proxy->reference==image.id) {
      const auto node=group.gltf_proxy->node;
      if(node>=frame->source->nodes.size() || !frame->source->nodes[node].mesh)continue;
      const auto& primitives=frame->source->meshes.at(*frame->source->nodes[node].mesh).primitives;
      auto& assignments=frame->surface_materials[node];
      for(std::size_t primitive=0;primitive<primitives.size();++primitive) {
        // The Material's graph decides Double Sided (its Surface Output); the file's material
        // is only where an imported graph started.
        assignments.push_back(document.surface_materials.resolve(group.id,{image.id,image.digest,node,primitive},false));
        {
          const auto* shown=document.owning_artboard(image.id);
          const double fps=shown?shown->timeline.fps:document.timeline().fps;
          if(!apply_shader_graph(document,image.id,time*fps,assignments.back()))
            frame->texture_warning="Material texture is missing; choose or relink the texture node's Source in the Material graph. Neutral texture values are used.";
        }
        if(const auto* tag=document.surface_materials.find_tag(assignments.back().tag);tag && !tag->fields.empty()) {
          const auto* board=document.owning_artboard(image.id);
          const auto placement=document.world_matrix(image.id).value_or(AffineTransform{});
          const auto board_world=board?document.world_matrix(board->id).value_or(AffineTransform{}):AffineTransform{};
          const bool layered=enclosing_layer_3d(document,image.id).has_value();
          auto bounds=board && layered?transformed_bounds(Rect{0,0,board->width,board->height},board_world):transformed_bounds(Rect{-image.width/2,-image.height/2,image.width,image.height},placement);
          const AffineTransform local_from_film{image.width,0,0,image.height,-image.width/2,-image.height/2};
          if(!layered)if(const auto projected=perspective_object_mapping(document,image.id);projected && *projected!=projective(placement)) {
            const auto film=compose(*projected,projective(local_from_film));
            std::optional<Rect> domain;
            bool valid=true;
            for(const Point corner:{Point{0,0},Point{1,0},Point{1,1},Point{0,1}}) {
              const auto point=film.map(corner);
              if(!point || !film.in_front(corner)){valid=false;break;}
              if(!domain)domain=Rect{point->x,point->y,0,0};
              else {const double right=std::max(domain->x+domain->width,point->x),bottom=std::max(domain->y+domain->height,point->y);
                domain->x=std::min(domain->x,point->x);domain->y=std::min(domain->y,point->y);
                domain->width=right-domain->x;domain->height=bottom-domain->y;}
            }
            if(valid && domain && !domain->empty()) {bounds=*domain;assignments.back().field_projective_from_film=film;}
          }
          std::shared_ptr<MaterialFieldMapCache> local;auto& storage=cache?*cache:local;
          if(!storage)storage=std::make_shared<MaterialFieldMapCache>();
          EvalContext fallback;
          assignments.back().field_map=storage->sample(context?*context:fallback,document,*tag,bounds);
          assignments.back().document_from_artboard=board_world;
          assignments.back().document_from_film=compose(placement,AffineTransform{image.width,0,0,image.height,-image.width/2,-image.height/2});
        }
      }
    }
    frame->settings=*image.gltf;frame->seconds=gltf_source_time(document,image,time);
    // Displacement (SG-007): the enclosing 3D layer's Dicing Rate; outside a layer the default.
    if(const auto layer=enclosing_layer_3d(document,image.id))
      if(const auto* layer_settings=document.layers_3d.find(*layer))frame->dicing_rate=layer_settings->dicing_rate;
    const auto& settings=frame->settings;
    if(std::size_t(settings.scene)>=frame->source->scenes.size())throw std::runtime_error("Selected glTF scene is missing");
    if(settings.clip>=0 && std::size_t(settings.clip)>=frame->source->clips.size())throw std::runtime_error("Selected glTF animation is missing");
    if(settings.imported_camera>=0 && (std::size_t(settings.imported_camera)>=frame->source->nodes.size() || !frame->source->nodes[std::size_t(settings.imported_camera)].camera))throw std::runtime_error("Selected glTF camera is missing");
    frame->pose=std::make_shared<const GltfPose>(sample_gltf_pose(*frame->source,
        settings.clip<0 ? std::nullopt : std::optional<std::size_t>(settings.clip),frame->seconds));
    // Resolve managed authored colors while the evaluator's document color context is active.
    frame->settings.ground_color=color_in_space(frame->settings.ground_color,ColorSpace::linear_srgb);
    for(auto& light:frame->settings.lights)light.color=color_in_space(light.color,ColorSpace::linear_srgb);
    // Raster target follows reference aspect; preview resolution is bounded separately by the adapter.
    if(!std::isfinite(image.width) || !std::isfinite(image.height) || image.width>8192 || image.height>8192)
      throw std::runtime_error("glTF target extent exceeds 8192-pixel limit; reduce reference dimensions");
    frame->width=unsigned(std::max(1.,std::ceil(image.width)));
    frame->height=unsigned(std::max(1.,std::ceil(image.height)));
    if(!enclosing_layer_3d(document,image.id) && frame->settings.imported_camera<0 && !frame->settings.native_camera.empty()) {
      const Uuid id(frame->settings.native_camera);const auto* lens=camera_of(document,id);
      const auto camera=spatial_world(document,id),object=spatial_world(document,image.id);
      if(!lens || !camera || !object)throw std::runtime_error("Referenced native camera is unavailable");
      const auto view=inverse(*camera);if(!view)throw std::runtime_error("Native camera transform is singular");
      CameraView camera_view{*lens,*view,image.width,image.height};const auto intrinsics=camera_intrinsics(camera_view);
      // glTF metres, Y up / -Z forward -> Vecto physical pixels, Y down / +Z forward.
      const double units=length_to_pixels(100,LengthUnit::centimeters);
      SpatialMatrix source_to_local;source_to_local.m={units,0,0,0,0,-units,0,0,0,0,-units,0,0,0,0,1};
      SpatialMatrix view_to_gltf;view_to_gltf.m={1/units,0,0,0,0,-1/units,0,0,0,0,-1/units,0,0,0,0,1};
      const auto model=inverse(compose(view_to_gltf,compose(*view,compose(*object,source_to_local))));
      if(!model)throw std::runtime_error("glTF reference transform is singular");
      frame->camera_world=model->m;frame->near_plane=camera_view.near_depth()/units;frame->far_plane=camera_view.far_depth()/units;
      const double n=frame->near_plane,f=frame->far_plane,w=image.width,h=image.height;
      if(intrinsics.orthographic)frame->projection={2*intrinsics.fx*units/w,0,0,2*intrinsics.cx/w-1,0,2*intrinsics.fy*units/h,0,1-2*intrinsics.cy/h,0,0,-2/(f-n),-(f+n)/(f-n),0,0,0,1};
      else frame->projection={2*intrinsics.fx/w,0,1-2*intrinsics.cx/w,0,0,2*intrinsics.fy/h,2*intrinsics.cy/h-1,0,0,0,-(f+n)/(f-n),-2*f*n/(f-n),0,0,-1,0};
      frame->native_camera=true;
    }
    pixels->width=frame->width;pixels->height=frame->height;
    if(!gltf_rendering_available()) pixels->status="glTF rendering is unavailable in this build; a qualified GPU adapter is required";
    pixels->external=std::move(frame);
  } catch(const std::exception& error) {pixels->status=error.what();}
  return pixels;
}
}
