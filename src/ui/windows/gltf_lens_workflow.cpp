#include "gltf_lens_workflow.hpp"
#include "desktop_window.hpp"
#include "gltf_link_job.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "renderer/gltf/layer_session.hpp"
#include "renderer/gltf/layer_lens_resolve.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include "renderer/skia_working_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/solid_scene.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <limits>
#include <stdexcept>
namespace vecto_desktop {
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
bool red(QColor c){return c.red()>230 && c.green()<40 && c.blue()<40;}
bool cyan(QColor c){return c.red()<40 && c.green()>210 && c.blue()>210;}
std::size_t differences(const QImage& a,const QImage& b) {
  require(a.size()==b.size(),"Lens capture film dimensions changed");std::size_t count{};
  for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x) {
    const auto p=a.pixelColor(x,y),q=b.pixelColor(x,y);
    count+=std::abs(p.red()-q.red())+std::abs(p.green()-q.green())+std::abs(p.blue()-q.blue())>20;
  }
  return count;
}
}
void qualify_filament_lens(VectoWindow& window,const QDir& output,vecto::core::Uuid layer,vecto::core::Uuid original,
    const std::function<void(const QString&)>& capture_source,const std::function<void()>& toggle) {
  using namespace vecto::core;auto& editor=window.editor();
  const auto path=qEnvironmentVariable("VECTO_GLTF_PLANAR_OPAQUE_SOURCE");require(!path.isEmpty(),"Lens oracle requires planar opaque fixture");
  const auto restore=output.filePath("lens-original.vecto").toStdString();require(editor.session.save(restore).ok,"Save original lens scene");
  const auto camera=editor.session.document().artboard().output_camera;require(camera.has_value(),"Lens fixture requires authored output camera");
  require(editor.timeline.set_current_frame(0).ok,"Start lens fixture at frame zero");window.sync_panels({});
  SolidSourceCache sources;std::array<double,3> low,high;low.fill(std::numeric_limits<double>::infinity());high.fill(-low[0]);
  const auto gathers=vecto::solid::gather_layers_3d(editor.frame.scene(),editor.session.displayed_document(),{},&sources);
  for(const auto& [key,gather]:gathers){(void)key;for(const auto& object:gather.objects)if(object.gltf && object.gltf_bounds.valid)
    for(unsigned corner=0;corner<8;++corner) {
      const auto& b=object.gltf_bounds;const auto p=object.placement.map({corner&1?b.maximum[0]:b.minimum[0],corner&2?b.maximum[1]:b.minimum[1],corner&4?b.maximum[2]:b.minimum[2]});
      const std::array v{p.x,p.y,p.z};for(unsigned axis=0;axis<3;++axis){low[axis]=std::min(low[axis],v[axis]);high[axis]=std::max(high[axis],v[axis]);}
    }}
  require(std::isfinite(low[0]),"Lens fixture requires mesh bounds");
  const double width=std::max(high[0]-low[0],high[1]-low[1])*.6,scale=width/(2*gltf_source_to_spatial().m[0]);
  require(editor.session.set_selection(original).ok && editor.properties.set_properties({{"node.enabled",false}}).ok,"Hide original source for lens oracle");
  ImageIntent request;request.locator=path.toStdString();request.relative_path=false;
  auto prepared=vecto::ui::windows::prepare_gltf_reference(std::move(request),true,{});
  require(editor.session.set_selection(layer).ok && editor.images.place_images({prepared.intent},CreationMode::child).ok,"Place red lens oracle plane");
  require(editor.properties.set_properties({{"transform.position.x",(low[0]+high[0])*.5+width*.25},{"transform.position.y",(low[1]+high[1])*.5},
      {"transform.position.z",(low[2]+high[2])*.5},{"transform.scale.x",scale},{"transform.scale.y",scale},{"transform.scale.z",scale}}).ok,"Fit lens oracle plane");
  // Auto-placement makes the layer spatial. A child's false flag does not cancel
  // inherited 3D: match the existing mixed flat/mesh fixture's planar parent.
  require(editor.session.set_selection(layer).ok && editor.properties.set_properties({{std::string(kSpatialEnabled),false}}).ok,
      "Make layer planar while retaining the mesh spatial intent");
  const auto& board=editor.session.document().artboard();
  const auto parent_world=editor.session.document().world_transform(layer);
  const auto parent_inverse=parent_world?inverse(affine_from(*parent_world)):std::nullopt;
  require(parent_inverse.has_value(),"Lens flat reference requires invertible layer placement");
  const auto flat_bounds=transformed_bounds(Rect{board.width*.15,board.height*.15,160,160},*parent_inverse);
  require(editor.session.set_selection(layer).ok && editor.creation.create_rectangle(CreationMode::child).ok,"Create flat cyan lens reference");
  require(editor.properties.set_properties({{std::string(kSpatialEnabled),false},{std::string(kPrimitiveWidth),flat_bounds.width},{std::string(kPrimitiveHeight),flat_bounds.height},
      {"transform.position.x",flat_bounds.x+flat_bounds.width*.5},{"transform.position.y",flat_bounds.y+flat_bounds.height*.5},{std::string(kBaseFillColor),Color{0,255,255,255}}}).ok,"Place flat cyan lens reference");
  const auto capture=[&](const QString& name) {
    const auto selected=editor.session.selection();require(editor.session.set_selection({},std::nullopt,false).ok,"Hide lens proof selection");
    window.sync_panels({});capture_source(name);require(editor.session.set_selection(selected.ordered,selected.primary,false).ok,"Restore lens proof selection");
    QImage pixels(output.filePath(name));const auto& artboard=editor.session.document().artboard();const auto world=affine_from(artboard.transform);
    const double ratio=double(pixels.width())/window.canvas().width();double l=1e30,t=l,r=-l,b=-l;
    for(const auto p:std::array<Point,4>{{{0,0},{artboard.width,0},{0,artboard.height},{artboard.width,artboard.height}}}) {
      const auto v=window.canvas().view_point_for_world(transform_point(world,p));l=std::min(l,v.x()*ratio);r=std::max(r,v.x()*ratio);t=std::min(t,v.y()*ratio);b=std::max(b,v.y()*ratio);
    }
    const auto film=QRectF(l,t,r-l,b-t).toAlignedRect().intersected(pixels.rect());require(!film.isEmpty(),"Lens film outside viewport");return pixels.copy(film);
  };
  require(editor.session.set_selection(*camera).ok && editor.properties.set_properties({{"camera.distortion_k1",0.}}).ok &&
      editor.timeline.add_or_update_key("camera.distortion_k1").ok,"Key pinhole lens");
  const auto pinhole=capture("lens-pinhole.png");
  require(editor.timeline.set_current_frame(24).ok && editor.properties.set_properties({{"camera.distortion_k1",.35}}).ok &&
      editor.timeline.add_or_update_key("camera.distortion_k1").ok,"Key distorted lens");
  const auto distorted=capture("lens-distorted.png");std::size_t warped{},flat{},flat_changed{};
  for(int y=0;y<distorted.height();++y)for(int x=0;x<distorted.width();++x) {
    const auto a=pinhole.pixelColor(x,y),b=distorted.pixelColor(x,y);warped+=red(a)!=red(b);flat+=cyan(a);flat_changed+=cyan(a)!=cyan(b);
  }
  require(warped>100 && flat>100 && flat_changed<10,"Lens must warp spatial mesh while preserving flat paint");
  const auto warm=vecto::renderer::gltf::layer_lifetime_stats();
  require(editor.timeline.set_current_frame(12).ok,"Sample interpolated camera lens");const auto mid=capture("lens-midpoint.png");
  require(differences(mid,pinhole)>100 && differences(mid,distorted)>100,"Camera lens animation did not sample");
  require(editor.timeline.set_current_frame(24).ok,"Restore distorted lens sample");
  require(differences(distorted,capture("lens-resampled.png"))<100,"Lens sample did not reproduce pixels");
  const auto reused=vecto::renderer::gltf::layer_lifetime_stats();
  require(warm.engines==reused.engines && warm.material_uploads==reused.material_uploads,"Lens levels rebuilt engine or materials");
  const auto document=DocumentCodec::encode(editor.session.document());toggle();const auto native=capture("lens-native.png");toggle();
  require(DocumentCodec::encode(editor.session.document())==document,"Lens renderer toggle changed source intent");
  std::size_t union_pixels{},agreement{};
  for(int y=0;y<native.height();++y)for(int x=0;x<native.width();++x){const bool a=red(distorted.pixelColor(x,y)),b=red(native.pixelColor(x,y));union_pixels+=a||b;agreement+=a&&b;}
  require(union_pixels>100 && agreement*100>union_pixels*95,"Filament lens footprint disagrees with native primary rays");
  const auto saved=output.filePath("lens-clean.vecto").toStdString();require(editor.session.save(saved).ok && editor.session.open(saved).ok && editor.timeline.set_current_frame(24).ok,"Reopen keyed lens fixture");
  require(differences(distorted,capture("lens-reopened.png"))<100 && DocumentCodec::encode(editor.session.document())==document,"Lens persistence changed pixels or intent");
  // Explicit budget ownership regression: the completed GPU alias must keep its
  // allocation charged after its temporary resolve owner is destroyed.
  std::string context_error;const auto context=vecto::renderer::linux_platform::shared_canvas_context(context_error);require(bool(context),"Lens budget GPU context unavailable");
  const auto view=output_camera_view(editor.session.displayed_document(),editor.session.displayed_document().artboard());require(view.has_value(),"Lens budget output camera unavailable");
  vecto::solid::SolidFrameInput frame;frame.camera=*view;frame.width=64;frame.height=64;frame.film={view->width,0,0,0,view->height,0};
  ResourceBudget budget{16U<<20};sk_sp<SkImage> retained;
  {
    vecto::renderer::gltf::LayerLensResolve resolve(frame,context->context.get(),budget,EvaluationQuality::interactive);
    while(!resolve.complete()) {
      auto source=SkSurfaces::RenderTarget(context->context.get(),skgpu::Budgeted::kYes,vecto::renderer::working_info(int(resolve.width()),int(resolve.height())));
      require(bool(source),"Lens budget source surface unavailable");source->getCanvas()->clear(SK_ColorRED);resolve.accept(source->makeImageSnapshot());
    }
    retained=resolve.image();
  }
  require(retained && budget.usage().used>=64U*64U*8U,"Lens snapshot released its resource charge before GPU retirement");
  retained.reset();context->context->flushAndSubmit(GrSyncCpu::kYes);context->context->performDeferredCleanup(std::chrono::milliseconds{0});
  require(budget.usage().used==0,"Retired lens snapshot retained its resource charge");
  require(window.canvas().metrics().interactive_readbacks==0,"Lens resolve introduced interactive readbacks");
  require(editor.session.open(restore).ok,"Restore original lens scene");window.sync_panels({});capture_source("lens-original-restored.png");
  std::printf("Filament lens warped=%zu native=%zu/%zu flat=%zu animation, persistence and budget passed\n",warped,agreement,union_pixels,flat);
}
}
