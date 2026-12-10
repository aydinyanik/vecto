#include "gltf_alpha_workflow.hpp"
#include "desktop_window.hpp"
#include "gltf_link_job.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
namespace vecto_desktop {
namespace {
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
struct Bounds final {
  std::array<double,3> low,high;
  Bounds(){low.fill(std::numeric_limits<double>::infinity());high.fill(-std::numeric_limits<double>::infinity());}
};
Bounds mesh_bounds(VectoWindow& window) {
  vecto::core::SolidSourceCache sources;Bounds result;
  const auto gathers=vecto::solid::gather_layers_3d(window.editor().frame.scene(),window.editor().session.displayed_document(),{},&sources);
  for(const auto& [unused,gather]:gathers) {(void)unused;
    for(const auto& object:gather.objects)if(object.gltf && object.gltf_bounds.valid)
      for(unsigned corner=0;corner<8;++corner) {
        const auto& b=object.gltf_bounds;
        const auto p=object.placement.map({corner&1?b.maximum[0]:b.minimum[0],corner&2?b.maximum[1]:b.minimum[1],corner&4?b.maximum[2]:b.minimum[2]});
        const std::array values{p.x,p.y,p.z};
        for(unsigned axis=0;axis<3;++axis){result.low[axis]=std::min(result.low[axis],values[axis]);result.high[axis]=std::max(result.high[axis],values[axis]);}
      }
  }
  return result;
}
double linear(int channel) {const double c=channel/255.;return c<=.04045?c/12.92:std::pow((c+.055)/1.055,2.4);}
double encoded(double c) {return 255*(c<=.0031308?12.92*c:1.055*std::pow(c,1/2.4)-.055);}
bool red(QColor c){return c.red()>245 && c.green()<20 && c.blue()<20;}
bool cyan(QColor c){return c.red()<40 && c.green()>210 && c.blue()>210;}
bool mixed(QColor c){return c.red()>100 && c.red()<230 && c.green()>100 && c.blue()>100;}
std::size_t differences(const QImage& a,const QImage& b) {
  require(!a.isNull() && a.size()==b.size(),"Alpha fixture images differ in size");std::size_t count{};
  for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x) {
    const auto p=a.pixelColor(x,y),q=b.pixelColor(x,y);
    count+=std::abs(p.red()-q.red())+std::abs(p.green()-q.green())+std::abs(p.blue()-q.blue())>20;
  }
  return count;
}
}
void qualify_filament_alpha(VectoWindow& window,const QDir& output,vecto::core::Uuid layer,vecto::core::Uuid original,
    const std::function<void(const QString&)>& capture_source,const std::function<void()>& toggle) {
  using namespace vecto::core;auto& editor=window.editor();
  const auto alpha_path=qEnvironmentVariable("VECTO_GLTF_PLANAR_ALPHA_SOURCE");
  const auto opaque_path=qEnvironmentVariable("VECTO_GLTF_PLANAR_OPAQUE_SOURCE");
  require(!alpha_path.isEmpty() && !opaque_path.isEmpty(),"Planar alpha and opaque fixture paths are required");
  const auto original_file=output.filePath("alpha-original.vecto").toStdString();
  require(editor.session.save(original_file).ok,"Save original alpha qualification scene");
  const auto bounds=mesh_bounds(window);require(std::isfinite(bounds.low[0]),"Alpha fixture needs source mesh bounds");
  const double width=std::max(bounds.high[0]-bounds.low[0],bounds.high[1]-bounds.low[1])*.65;
  const double x=(bounds.low[0]+bounds.high[0])*.5,y=(bounds.low[1]+bounds.high[1])*.5,z=(bounds.low[2]+bounds.high[2])*.5;
  const double scale=width/(2*gltf_source_to_spatial().m[0]);
  require(editor.session.set_selection(original).ok && editor.properties.set_properties({{"node.enabled",false}}).ok,"Hide original mesh for analytic alpha oracle");
  const auto place=[&](const QString& path) {
    ImageIntent request;request.locator=path.toStdString();request.relative_path=false;
    auto prepared=vecto::ui::windows::prepare_gltf_reference(std::move(request),true,{});
    require(editor.session.set_selection(layer).ok && editor.images.place_images({prepared.intent},CreationMode::child).ok,"Place planar glTF alpha fixture");
    const auto owner=*editor.session.selection().primary;
    require(editor.properties.set_properties({{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z},
        {"transform.scale.x",scale},{"transform.scale.y",scale},{"transform.scale.z",scale}}).ok,"Fit analytic alpha plane to shared camera");
    return owner;
  };
  const auto alpha=place(alpha_path),opaque=place(opaque_path);
  const auto enabled=[&](Uuid owner,bool value) {require(editor.session.set_selection(owner).ok && editor.properties.set_properties({{"node.enabled",value}}).ok,"Toggle alpha fixture source");};
  const auto capture=[&](const QString& name) {
    const auto selected=editor.session.selection();
    require(editor.session.set_selection({},std::nullopt,false).ok,"Clear selection overlays for pixel proof");
    window.sync_panels({});capture_source(name);
    require(editor.session.set_selection(selected.ordered,selected.primary,false).ok,"Restore proof selection");
    QImage pixels(output.filePath(name));
    // Diagnostic screenshots include viewport controls. Compare the authored
    // artboard film, whose projection is independent of transient chrome hover.
    const auto& board=editor.session.document().artboard();const auto to_world=affine_from(board.transform);
    const double ratio=double(pixels.width())/window.canvas().width();
    double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
    for(const auto point:std::array<Point,4>{{{0,0},{board.width,0},{0,board.height},{board.width,board.height}}}) {
      const auto view=window.canvas().view_point_for_world(transform_point(to_world,point));
      left=std::min(left,view.x()*ratio);right=std::max(right,view.x()*ratio);
      top=std::min(top,view.y()*ratio);bottom=std::max(bottom,view.y()*ratio);
    }
    const auto film=QRectF(left,top,right-left,bottom-top).toAlignedRect().intersected(pixels.rect());
    require(!film.isEmpty(),"Alpha fixture artboard film is outside the viewport");return pixels.copy(film);
  };
  enabled(alpha,false);const auto solid=capture("alpha-opaque-reference.png");
  enabled(opaque,false);const auto empty=capture("alpha-empty-reference.png");
  enabled(alpha,true);const auto translucent=capture("alpha-isolated.png");
  require(!solid.isNull() && solid.size()==empty.size() && solid.size()==translucent.size(),"Alpha oracle image sizes differ");
  std::size_t tested{},correct{};
  for(int py=2;py<solid.height()-2;++py)for(int px=2;px<solid.width()-2;++px) {
    if(!red(solid.pixelColor(px,py)) || !red(solid.pixelColor(px-2,py)) || !red(solid.pixelColor(px+2,py)) ||
        !red(solid.pixelColor(px,py-2)) || !red(solid.pixelColor(px,py+2)))continue;
    ++tested;const auto a=solid.pixelColor(px,py),b=empty.pixelColor(px,py),actual=translucent.pixelColor(px,py);
    const std::array foreground{a.red(),a.green(),a.blue()},background{b.red(),b.green(),b.blue()},observed{actual.red(),actual.green(),actual.blue()};
    bool matches=true;for(unsigned c=0;c<3;++c)matches&=std::abs(observed[c]-encoded(.45*linear(foreground[c])+.55*linear(background[c])))<8;
    correct+=matches;
  }
  require(tested>100 && correct*100>tested*95,"Straight glTF BLEND colors violate analytic premultiplied alpha oracle");
  require(editor.session.set_selection(layer).ok && editor.creation.create_rectangle(CreationMode::child).ok,"Create cyan artwork intersection reference");
  const auto card=*editor.session.selection().primary;
  require(editor.properties.set_properties({{std::string(kSpatialEnabled),true},{std::string(kPrimitiveWidth),width*1.1},
      {std::string(kPrimitiveHeight),width*1.1},{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z-width*.6},
      {std::string(kBaseFillColor),Color{0,255,255,255}}}).ok,"Place cyan card in front of alpha mesh");
  const auto front=capture("alpha-card-front.png");
  require(editor.properties.set_properties({{"transform.position.z",z+width*.6}}).ok,"Move cyan card behind alpha mesh");
  const auto behind=capture("alpha-card-behind.png");std::size_t ordering{};
  for(int py=0;py<front.height();++py)for(int px=0;px<front.width();++px)
    ordering+=cyan(front.pixelColor(px,py)) && mixed(behind.pixelColor(px,py));
  require(ordering>100,"Disjoint translucent mesh and artwork do not follow shared depth");
  require(editor.properties.set_properties({{"transform.position.z",z}}).ok && editor.session.set_selection(alpha).ok &&
      editor.properties.set_properties({{"transform.rotation.y",45.}}).ok && editor.timeline.add_or_update_key("transform.rotation.y").ok,
      "Key translucent glTF mesh intersecting artwork");
  const auto crossing=capture("alpha-intersection.png");std::size_t rear{},forward{};
  for(int py=0;py<crossing.height();++py)for(int px=0;px<crossing.width();++px){rear+=cyan(crossing.pixelColor(px,py));forward+=mixed(crossing.pixelColor(px,py));}
  require(rear>100 && forward>100,"Intersecting alpha mesh must show artwork in front and behind");
  const auto document=DocumentCodec::encode(editor.session.document());toggle();const auto native=capture("alpha-native-intersection.png");toggle();
  require(DocumentCodec::encode(editor.session.document())==document,"Renderer switch changed alpha source intent");
  std::size_t agreement{};for(int py=0;py<crossing.height();++py)for(int px=0;px<crossing.width();++px)
    agreement+=mixed(crossing.pixelColor(px,py)) && mixed(native.pixelColor(px,py));
  require(agreement>100,"Alpha intersection disagrees with native primary composition");
  require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(alpha).ok &&
      editor.properties.set_properties({{"transform.rotation.y",-45.}}).ok &&
      editor.timeline.add_or_update_key("transform.rotation.y").ok,"Key reversed glTF alpha intersection");
  const auto reversed=capture("alpha-intersection-reversed.png");std::size_t swapped{};
  for(int py=0;py<crossing.height();++py)for(int px=0;px<crossing.width();++px)
    swapped+=mixed(crossing.pixelColor(px,py)) && cyan(reversed.pixelColor(px,py));
  require(swapped>100,"Sampled alpha mesh rotation did not reverse visibility");
  const auto before=DocumentCodec::encode(editor.session.document());
  require(editor.properties.set_properties({{"transform.position.z",z+width}}).ok && editor.session.undo().ok &&
      DocumentCodec::encode(editor.session.document())==before,"Undo alpha mesh edit");
  require(differences(reversed,capture("alpha-intersection-after-undo.png"))<100,"Undo alpha intersection changed pixels");
  const auto clean=output.filePath("alpha-intersection-clean.vecto").toStdString();
  require(editor.session.save(clean).ok && editor.session.open(clean).ok && editor.timeline.set_current_frame(24).ok,"Reopen alpha mesh intersection");
  const auto reopened=capture("alpha-intersection-reopened.png");
  const auto* authored=editor.session.document().raster.find_image(alpha);
  const auto* sampled=editor.session.displayed_document().raster.find_image(alpha);
  require(authored && sampled && authored->gltf_source && sampled->gltf_source==authored->gltf_source,
      "Reopened sampled alpha source differs from hydrated authored source");
  SolidSourceCache reopened_sources;
  const auto reopened_gathers=vecto::solid::gather_layers_3d(editor.frame.scene(),editor.session.displayed_document(),{},&reopened_sources);
  std::size_t reopened_meshes{};
  for(const auto& [key,gather]:reopened_gathers) { (void)key;
    for(const auto& object:gather.objects)reopened_meshes+=bool(object.gltf);
  }
  require(reopened_meshes>0,"Reopened alpha source is absent from evaluated mesh transport");
  require(differences(reversed,reopened)<100,"Reopened alpha intersection changed pixels");
  require(DocumentCodec::encode(editor.session.document())==before,"Source hydration changed authored alpha document");
  require(window.canvas().metrics().interactive_readbacks==0,"Alpha composition introduced interactive readbacks");
  require(editor.session.open(original_file).ok,"Restore original fixture after alpha qualification");window.sync_panels({});capture_source("alpha-original-restored.png");
  std::printf("Filament alpha oracle=%zu/%zu disjoint=%zu intersecting=%zu swapped=%zu animation, undo and persistence passed\n",correct,tested,ordering,agreement,swapped);
}
}
