#include "gltf_catcher_workflow.hpp"
#include "desktop_window.hpp"
#include "gltf_link_job.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
namespace vecto_desktop {
namespace {
void require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
void require_action(const vecto::core::ActionResult& result,const char* message){if(!result.ok)throw std::runtime_error(std::string(message)+": "+result.message);}
double linear(int value){const auto c=value/255.;return c<=.04045?c/12.92:std::pow((c+.055)/1.055,2.4);}
std::size_t differences(const QImage& a,const QImage& b){
  require(a.size()==b.size() && !a.isNull(),"Catcher proof image dimensions differ");std::size_t count{};
  for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x){const auto p=a.pixelColor(x,y),q=b.pixelColor(x,y);count+=std::abs(p.red()-q.red())+std::abs(p.green()-q.green())+std::abs(p.blue()-q.blue())>20;}return count;
}
std::array<std::size_t,4> receiver_pixels(const QImage& baseline,const QImage& shadowed) {
  require(!baseline.isNull() && baseline.size()==shadowed.size(),"Receiver image dimensions differ");
  std::size_t shadow{},correct{},foreground{},foreground_correct{};
  for(int py=2;py<baseline.height()-2;++py)for(int px=2;px<baseline.width()-2;++px){
    const auto a=baseline.pixelColor(px,py),b=shadowed.pixelColor(px,py);
    if(a.red()>245 && a.green()<20 && a.blue()<20){++foreground;foreground_correct+=std::abs(a.red()-b.red())+std::abs(a.green()-b.green())+std::abs(a.blue()-b.blue())<8;continue;}
    const bool colored=(std::abs(a.red()-210)<4 && std::abs(a.green()-90)<4 && std::abs(a.blue()-50)<4) || (std::abs(a.red()-40)<4 && std::abs(a.green()-170)<4 && std::abs(a.blue()-220)<4);
    if(!colored || a.red()+a.green()+a.blue()-b.red()-b.green()-b.blue()<24)continue;
    ++shadow;const std::array ratios{linear(b.red())/linear(a.red()),linear(b.green())/linear(a.green()),linear(b.blue())/linear(a.blue())};
    correct+=*std::max_element(ratios.begin(),ratios.end())-*std::min_element(ratios.begin(),ratios.end())<.13;
  }
  return {shadow,correct,foreground,foreground_correct};
}
double shadow_energy(const QImage& baseline,const QImage& image) {
  require(baseline.size()==image.size(),"Receiver shadow energy dimensions differ");double total{};
  for(int y=2;y<baseline.height()-2;++y)for(int x=2;x<baseline.width()-2;++x) {
    const auto a=baseline.pixelColor(x,y),b=image.pixelColor(x,y);
    const bool prefix=(std::abs(a.red()-210)<4 && std::abs(a.green()-90)<4 && std::abs(a.blue()-50)<4) ||
        (std::abs(a.red()-40)<4 && std::abs(a.green()-170)<4 && std::abs(a.blue()-220)<4);
    if(prefix)total+=std::max(0.,linear(a.red())+linear(a.green())+linear(a.blue())-linear(b.red())-linear(b.green())-linear(b.blue()));
  }
  return total;
}

}
void qualify_filament_catcher(VectoWindow& window,const QDir& output,vecto::core::Uuid layer,vecto::core::Uuid original,
    const std::function<void(const QString&)>& capture_source,const std::function<void()>& toggle) {
  using namespace vecto::core;auto& editor=window.editor();
  const auto path=qEnvironmentVariable("VECTO_GLTF_PLANAR_OPAQUE_SOURCE");require(!path.isEmpty(),"Catcher proof requires the planar opaque glTF fixture");
  const auto original_file=output.filePath("catcher-original.vecto").toStdString();require(editor.session.save(original_file).ok,"Save original catcher proof scene");
  SolidSourceCache sources;std::array<double,3> low,high;low.fill(std::numeric_limits<double>::infinity());high.fill(-std::numeric_limits<double>::infinity());
  const auto gathers=vecto::solid::gather_layers_3d(editor.frame.scene(),editor.session.displayed_document(),{},&sources);
  for(const auto& [unused,gather]:gathers){(void)unused;for(const auto& object:gather.objects)if(object.gltf && object.gltf_bounds.valid)
    for(unsigned corner=0;corner<8;++corner){const auto& b=object.gltf_bounds;const auto p=object.placement.map({corner&1?b.maximum[0]:b.minimum[0],corner&2?b.maximum[1]:b.minimum[1],corner&4?b.maximum[2]:b.minimum[2]});const std::array values{p.x,p.y,p.z};for(unsigned a=0;a<3;++a){low[a]=std::min(low[a],values[a]);high[a]=std::max(high[a],values[a]);}}}
  require(std::isfinite(low[0]),"Catcher proof needs source mesh bounds");
  const double w=std::max(high[0]-low[0],high[1]-low[1])*.45,x=(low[0]+high[0])*.5,y=(low[1]+high[1])*.5,z=(low[2]+high[2])*.5;
  const auto select=[&](Uuid owner){require(editor.session.set_selection(owner).ok,"Select catcher fixture object");};
  const auto enabled=[&](Uuid owner,bool value){select(owner);require(editor.properties.set_properties({{"node.enabled",value}}).ok,"Toggle catcher fixture object");};
  enabled(original,false);
  const auto& artboard=editor.session.document().artboard();
  const auto parent_world=editor.session.document().world_transform(layer);
  const auto parent_inverse=parent_world?inverse(affine_from(*parent_world)):std::nullopt;
  require(parent_inverse.has_value(),"Asymmetric prefix requires invertible parent placement");
  const auto patch=[&](double fraction,Color color){
    const auto bounds=transformed_bounds(Rect{0,artboard.height*fraction,artboard.width,artboard.height*.5},*parent_inverse);
    select(layer);require(editor.creation.create_rectangle(CreationMode::child).ok,"Create asymmetric catcher prefix");const auto owner=*editor.session.selection().primary;
    require(editor.properties.set_properties({{std::string(kSpatialEnabled),false},{std::string(kPrimitiveWidth),bounds.width},{std::string(kPrimitiveHeight),bounds.height},
        {"transform.position.x",bounds.x+bounds.width*.5},{"transform.position.y",bounds.y+bounds.height*.5},{std::string(kBaseFillColor),color}}).ok,"Place asymmetric catcher prefix");
    const auto& document=editor.session.document();const auto* pose=document.transform_of(owner);
    require(document.parent_of(owner)==std::optional{layer} && pose && !pose->spatial.enabled &&
        std::abs(pose->position.x-(bounds.x+bounds.width*.5))<1.e-6 && std::abs(pose->position.y-(bounds.y+bounds.height*.5))<1.e-6,
        "Prefix source parent/position does not match intended artboard half");
    const auto paint=base_paint(document,owner);require(paint.fill_enabled && paint.fill.color==color,"Prefix source color differs from authored split fixture");return owner;
  };
  const auto upper=patch(0,Color{210,90,50,255}),lower=patch(.5,Color{40,170,220,255});
  ImageIntent request;request.locator=path.toStdString();request.relative_path=false;
  auto prepared=vecto::ui::windows::prepare_gltf_reference(std::move(request),true,{});select(layer);
  require(editor.images.place_images({prepared.intent},CreationMode::child).ok,"Place opaque glTF catcher caster");const auto caster=*editor.session.selection().primary;
  const double scale=w/(2*gltf_source_to_spatial().m[0]);
  require(editor.properties.set_properties({{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z},
      {"transform.scale.x",scale},{"transform.scale.y",scale},{"transform.scale.z",scale}}).ok,"Fit opaque glTF caster");
  select(layer);require(editor.solids.create_shadow_catcher(CreationMode::child).ok,"Create native receiver in GLTF layer");const auto receiver=*editor.session.selection().primary;
  require_action(editor.properties.set_properties({{std::string(kPlaneWidth),w*3},{std::string(kPlaneHeight),w*3},{std::string(kPlaneShadowsOnTransparent),false}}),"Set catcher receiver parameters");
  require_action(editor.properties.set_properties({{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z+w*.65}}),"Place catcher behind foreground glTF mesh");
  select(layer);require(editor.solids.create_area_light(CreationMode::child).ok,"Create sampled native catcher light");const auto light=*editor.session.selection().primary;
  require_action(editor.properties.set_properties({{"transform.position.x",x-w},{"transform.position.y",y-w*.4},{"transform.position.z",z-w*2},{"transform.rotation.x",0.},{"transform.rotation.y",0.},{std::string(kTransformRotation),0.}}),"Position sampled native receiver light");
  require_action(editor.properties.set_properties({{std::string(kAreaLightWidth),w*.1},{std::string(kAreaLightHeight),w*.1},{std::string(kAreaLightPower),900000.},{std::string(kAreaLightSpread),150.}}),"Illuminate receiver with actual native area light");
  const auto* light_pose=editor.session.document().transform_of(light);
  require(editor.session.document().parent_of(light)==std::optional{layer} && light_pose && light_pose->spatial.enabled &&
      light_pose->spatial.rotation_x==0 && light_pose->spatial.rotation_y==0 && light_pose->rotation==0,
      "Receiver light must retain an explicit +Z emission pose in the intended layer");
  // Linked mesh placement enables its parent spatial domain; disable that parent
  // inheritance so the two intended flat prefix rectangles remain ordinary paint.
  select(layer);require_action(editor.properties.set_properties({{std::string(kSpatialEnabled),false}}),"Keep catcher prefix flat while mesh and receiver retain spatial intent");
  const auto capture=[&](const QString& name){
    auto& canvas=window.canvas();
    struct RestoreHelpers { ProductCanvas& canvas;bool visible;~RestoreHelpers(){canvas.set_helpers_visible(visible);} } restore{canvas,canvas.helpers_visible()};
    canvas.set_helpers_visible(false);
    require(editor.session.set_selection({},std::nullopt,false).ok,"Clear catcher proof overlays");window.sync_panels({});capture_source(name);QImage pixels(output.filePath(name));
    const auto& board=editor.session.document().artboard();const auto world=affine_from(board.transform);const double ratio=double(pixels.width())/window.canvas().width();
    double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
    for(const auto p:std::array<Point,4>{{{0,0},{board.width,0},{0,board.height},{board.width,board.height}}}){const auto view=window.canvas().view_point_for_world(transform_point(world,p));left=std::min(left,view.x()*ratio);right=std::max(right,view.x()*ratio);top=std::min(top,view.y()*ratio);bottom=std::max(bottom,view.y()*ratio);}
    const auto film=QRectF(left,top,right-left,bottom-top).toAlignedRect().intersected(pixels.rect());require(!film.isEmpty(),"Catcher proof artboard outside viewport");return pixels.copy(film);
  };
  select(receiver);require(editor.timeline.set_current_frame(0).ok && editor.properties.set_properties({{std::string(kPlaneOpacity),0.}}).ok && editor.timeline.add_or_update_key(std::string(kPlaneOpacity)).ok,"Key zero receiver contribution");
  const auto baseline=capture("catcher-prefix-baseline.png");
  std::array<std::size_t,2> prefix_pixels{};
  for(int py=0;py<baseline.height();++py)for(int px=0;px<baseline.width();++px){const auto c=baseline.pixelColor(px,py);
    prefix_pixels[0]+=std::abs(c.red()-210)<4 && std::abs(c.green()-90)<4 && std::abs(c.blue()-50)<4;
    prefix_pixels[1]+=std::abs(c.red()-40)<4 && std::abs(c.green()-170)<4 && std::abs(c.blue()-220)<4;}
  require(prefix_pixels[0]>100 && prefix_pixels[1]>100,"Catcher baseline must contain both asymmetric prefix colors");
  require(editor.timeline.set_current_frame(12).ok,"Set shadow receiver key time");select(receiver);
  require(editor.properties.set_properties({{std::string(kPlaneOpacity),1.}}).ok && editor.timeline.add_or_update_key(std::string(kPlaneOpacity)).ok,"Key full receiver contribution");
  const auto shadowed=capture("catcher-colored-prefix.png");const auto [shadow,correct,foreground,foreground_correct]=receiver_pixels(baseline,shadowed);
  std::printf("Filament catcher pixels shadow=%zu correct=%zu foreground=%zu unchanged=%zu\n",shadow,correct,foreground,foreground_correct);
  require(shadow>50 && correct*100>shadow*90,"Receiver colored prefix orientation or per-channel attenuation is incorrect");
  require(foreground>100 && foreground_correct*100>foreground*98,"Receiver correction contaminated foreground opaque depth");
  enabled(caster,false);const auto unoccluded=capture("catcher-no-caster.png");require(differences(shadowed,unoccluded)>100,"Receiver does not react to removal of the sampled glTF caster");enabled(caster,true);
  enabled(upper,false);enabled(lower,false);const auto transparent_off=capture("catcher-transparent-off.png");select(receiver);
  require(editor.properties.set_properties({{std::string(kPlaneShadowsOnTransparent),true}}).ok,"Enable receiver shadows on transparent canvas");const auto transparent_on=capture("catcher-transparent-on.png");
  require(differences(transparent_off,transparent_on)>50,"Receiver transparent shadow toggle did not change pixels");
  enabled(upper,true);enabled(lower,true);select(receiver);require(editor.properties.set_properties({{std::string(kPlaneShadowsOnTransparent),false}}).ok,"Restore colored receiver prefix");
  require(editor.timeline.set_current_frame(0).ok,"Resample zero catcher opacity");require(differences(baseline,capture("catcher-animation-zero.png"))<100,"Sampled zero receiver opacity changed baseline");
  require(editor.timeline.set_current_frame(12).ok,"Resample full catcher opacity");const auto authored=DocumentCodec::encode(editor.session.document());
  const auto clean=output.filePath("catcher-clean.vecto").toStdString();require(editor.session.save(clean).ok && editor.session.open(clean).ok && editor.timeline.set_current_frame(12).ok,"Reopen catcher composition");
  require(differences(shadowed,capture("catcher-reopened.png"))<100,"Reopened catcher composition changed pixels");require(DocumentCodec::encode(editor.session.document())==authored,"Reopening receiver changed authored intent");
  if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CATCHER_LENS_QUALIFY")) {
    const auto camera=editor.session.document().artboard().output_camera;require(camera.has_value(),"Receiver lens proof requires output camera");
    select(*camera);require_action(editor.properties.set_properties({{"camera.distortion_k1",.25}}),"Distort receiver camera");
    require(editor.timeline.set_current_frame(0).ok,"Sample zero receiver under lens");const auto lens_base=capture("catcher-lens-baseline.png");
    require(editor.timeline.set_current_frame(12).ok,"Sample full receiver under lens");const auto lens_shadow=capture("catcher-lens-colored-prefix.png");
    const auto [lens_count,lens_correct,lens_front,lens_front_correct]=receiver_pixels(lens_base,lens_shadow);
    std::printf("Filament catcher lens pixels shadow=%zu correct=%zu foreground=%zu unchanged=%zu\n",lens_count,lens_correct,lens_front,lens_front_correct);
    require(lens_count>50 && lens_correct*100>lens_count*90,"Distorted receiver lost asymmetric raw prefix orientation or attenuation");
    require(lens_front>100 && lens_front_correct*100>lens_front*98,"Distorted receiver correction contaminated opaque foreground");
    require(differences(shadowed,lens_shadow)>100,"Receiver lens combination did not distort spatial content");
    const auto lens_file=output.filePath("catcher-lens-clean.vecto").toStdString();
    require(editor.session.save(lens_file).ok && editor.session.open(lens_file).ok && editor.timeline.set_current_frame(12).ok,"Reopen distorted receiver");
    require(differences(lens_shadow,capture("catcher-lens-reopened.png"))<100,"Reopened distorted receiver changed pixels");
    select(*camera);require_action(editor.properties.set_properties({{"camera.distortion_k1",0.}}),"Restore pinhole receiver camera");
    std::printf("Filament catcher lens asymmetric prefix=%zu/%zu foreground=%zu/%zu passed\n",lens_correct,lens_count,lens_front_correct,lens_front);
  }
  toggle();capture("catcher-native.png");toggle();require(DocumentCodec::encode(editor.session.document())==authored,"Renderer toggle changed receiver intent");
  if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CATCHER_MULTI_QUALIFY")) {
    // Separate the receivers vertically so the front plane does not completely
    // shield the rear plane from the same native emitter.
    select(receiver);require_action(editor.properties.set_properties({{std::string(kPlaneHeight),w*.8}}),"Bound first receiver height");
    require_action(editor.properties.set_properties({{"transform.position.y",y-w*.45}}),"Place first receiver in upper shadow region");
    select(layer);require_action(editor.properties.set_properties({{std::string(kLayer3DSamples),64.}}),"Set receiver coverage samples");
    require(editor.solids.create_shadow_catcher(CreationMode::child).ok,"Create second physical receiver");const auto second=*editor.session.selection().primary;
    require_action(editor.properties.set_properties({{std::string(kPlaneWidth),w*3},{std::string(kPlaneHeight),w*.8},
        {std::string(kPlaneOpacity),0.},{std::string(kPlaneShadowsOnTransparent),false}}),"Set second receiver coverage");
    require_action(editor.properties.set_properties({{"transform.position.x",x},{"transform.position.y",y+w*.45},{"transform.position.z",z+w*1.1}}),"Place second receiver behind first");
    require(editor.timeline.add_or_update_key(std::string(kPlaneOpacity)).ok,"Key empty second receiver at frame12");
    // Catcher outlines remain visible independently of the helpers toggle. Keep
    // the exact same receiver geometry in the zero-contribution reference.
    require(editor.timeline.set_current_frame(0).ok,"Sample multiple receiver baseline");
    const auto multi_baseline=capture("catcher-multiple-baseline.png");
    require(editor.timeline.set_current_frame(12).ok,"Restore first receiver contribution");
    const auto empty_second=capture("catcher-multiple-empty.png");const auto empty_pixels=receiver_pixels(multi_baseline,empty_second);
    require(empty_pixels[0]>50 && empty_pixels[1]*100>empty_pixels[0]*90,"Empty second receiver lost first receiver attenuation");
    require(editor.timeline.set_current_frame(24).ok,"Sample second receiver key");select(second);
    require(editor.properties.set_properties({{std::string(kPlaneOpacity),.6}}).ok && editor.timeline.add_or_update_key(std::string(kPlaneOpacity)).ok,"Key partial second receiver");
    const auto multiple=capture("catcher-multiple.png");require(differences(empty_second,multiple)>100,"Second receiver contributes no ordered shadow correction");
    const auto multi_pixels=receiver_pixels(multi_baseline,multiple);
    require(multi_pixels[0]>50 && multi_pixels[1]*100>multi_pixels[0]*90,"Multiple receivers lost colored prefix attenuation");
    require(multi_pixels[2]>100 && multi_pixels[3]*100>multi_pixels[2]*98,"Multiple receivers contaminated foreground depth");
    require(editor.timeline.set_current_frame(12).ok,"Resample empty second receiver");require(differences(empty_second,capture("catcher-multiple-animation-zero.png"))<100,"Second receiver animation did not restore empty contribution");
    require(editor.timeline.set_current_frame(24).ok,"Restore partial second receiver");
    const auto multi_authored=DocumentCodec::encode(editor.session.document());const auto multi_file=output.filePath("catcher-multiple-clean.vecto").toStdString();
    require(editor.session.save(multi_file).ok && editor.session.open(multi_file).ok && editor.timeline.set_current_frame(24).ok,"Reopen multiple receiver composition");
    require(differences(multiple,capture("catcher-multiple-reopened.png"))<100 && DocumentCodec::encode(editor.session.document())==multi_authored,"Multiple receiver reopen changed pixels or intent");
    ImageIntent alpha_request;alpha_request.locator=qEnvironmentVariable("VECTO_GLTF_PLANAR_ALPHA_SOURCE").toStdString();alpha_request.relative_path=false;
    require(!alpha_request.locator.empty(),"Receiver alpha proof requires planar .45 alpha fixture");
    auto alpha_source=vecto::ui::windows::prepare_gltf_reference(std::move(alpha_request),true,{});select(layer);
    require(editor.images.place_images({alpha_source.intent},CreationMode::child).ok,"Place alpha GLTF shadow caster");
    require_action(editor.properties.set_properties({{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z},
        {"transform.scale.x",scale},{"transform.scale.y",scale},{"transform.scale.z",scale}}),"Fit alpha shadow caster");enabled(caster,false);
    const auto alpha=capture("catcher-multiple-alpha.png");const auto opaque_energy=shadow_energy(multi_baseline,multiple),alpha_energy=shadow_energy(multi_baseline,alpha);
    require(alpha_energy>50 && alpha_energy<opaque_energy*.85,"GLTF material alpha does not produce a partial physical shadow");
    std::printf("Filament multiple receivers keyed opacity/reopen and alpha shadow energy=%g opaque=%g passed\n",alpha_energy,opaque_energy);
  }
  require(window.canvas().metrics().interactive_readbacks==0,"Receiver composition introduced interactive readbacks");
  require(editor.session.open(original_file).ok,"Restore original catcher scene");window.sync_panels({});capture_source("catcher-original-restored.png");
  std::printf("Filament catcher colored shadows=%zu/%zu foreground=%zu/%zu animation, transparent toggle and reopen passed\n",correct,shadow,foreground_correct,foreground);
}
}
