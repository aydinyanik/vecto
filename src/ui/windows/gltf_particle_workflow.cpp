#include "gltf_particle_workflow.hpp"
#include "desktop_window.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/document_codec.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
namespace vecto_desktop {
namespace {
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
std::size_t differences(const QImage& a,const QImage& b,int tolerance=12) {
  require(!a.isNull() && a.size()==b.size(),"Particle proof images differ in size");
  std::size_t count{};
  for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x) {
    const auto first=a.pixelColor(x,y),second=b.pixelColor(x,y);
    if(std::abs(first.red()-second.red())+std::abs(first.green()-second.green())+
        std::abs(first.blue()-second.blue())>tolerance)++count;
  }
  return count;
}
}
void qualify_filament_particles(VectoWindow& window,const QDir& output,vecto::core::Uuid layer,
    const std::function<void(const QString&)>& capture_source,const std::function<void()>& toggle) {
  using namespace vecto::core;
  auto& editor=window.editor();
  const auto original=output.filePath("particle-original.vecto").toStdString();
  require(editor.session.save(original).ok,"Save pre-particle fixture");
  SolidSourceCache sources;
  const auto gathers=vecto::solid::gather_layers_3d(editor.frame.scene(),editor.session.displayed_document(),{},&sources);
  std::array<double,3> low,high;low.fill(std::numeric_limits<double>::infinity());high.fill(-std::numeric_limits<double>::infinity());
  for(const auto& [unused,gather]:gathers) {(void)unused;
    for(const auto& object:gather.objects)if(object.gltf && object.gltf_bounds.valid)
      for(unsigned corner=0;corner<8;++corner) {
        const auto& b=object.gltf_bounds;
        const auto point=object.placement.map({corner&1?b.maximum[0]:b.minimum[0],corner&2?b.maximum[1]:b.minimum[1],corner&4?b.maximum[2]:b.minimum[2]});
        const std::array values{point.x,point.y,point.z};
        for(unsigned axis=0;axis<3;++axis){low[axis]=std::min(low[axis],values[axis]);high[axis]=std::max(high[axis],values[axis]);}
      }
  }
  require(std::isfinite(low[0]),"Particle fixture needs imported mesh bounds");
  const double radius=std::max(high[0]-low[0],high[1]-low[1])*.35;
  require(editor.timeline.set_current_frame(0).ok && editor.session.set_selection(layer).ok &&
      editor.creation.create_particles_3d(Particle3DRole::system,CreationMode::child).ok,"Create particle system inside 3D Layer");
  const auto system=*editor.session.selection().primary;
  const auto emitter=editor.session.document().find_group(system)->children.front();
  require(editor.properties.set_properties({{"particles3d.maximum",5000.0}}).ok &&
      editor.session.set_selection(emitter).ok,"Set bounded particle capacity");
  require(editor.properties.set_properties({{"particles3d.rate",4000.0},{"particles3d.lifetime",4.0},
      {"particles3d.radius",radius},{"particles3d.speed",radius*.2},
      {"transform.position.x",(low[0]+high[0])*.5},{"transform.position.y",(low[1]+high[1])*.5},
      {"transform.position.z",(low[2]+high[2])*.5}}).ok,"Place particle emitter around imported mesh");
  require(editor.timeline.add_or_update_key("particles3d.radius").ok && editor.timeline.set_current_frame(24).ok &&
      editor.properties.set_properties({{"particles3d.radius",radius*1.7}}).ok &&
      editor.timeline.add_or_update_key("particles3d.radius").ok,"Animate particle emitter radius");
  const auto frame=particle_3d_frame(editor.session.document(),system,24);
  require(frame && frame->runs.size()>1 && frame->runs.front().radius!=frame->runs.back().radius,
      "Authored radius track did not sample into particle birth runs");
  const auto capture=[&](const QString& name) {
    const auto selected=editor.session.selection();
    require(editor.session.set_selection({},std::nullopt,false).ok,"Clear selection overlays for pixel proof");
    window.sync_panels({});capture_source(name);
    require(editor.session.set_selection(selected.ordered,selected.primary,false).ok,"Restore proof selection");
    return QImage(output.filePath(name));
  };;
  const auto filament=capture("filament-particles.png");
  require(editor.session.set_selection(system).ok && editor.properties.set_properties({{"node.enabled",false}}).ok,"Hide particle system");
  const auto filament_hidden=capture("filament-particles-hidden.png");
  const auto visible=differences(filament,filament_hidden);
  require(visible>100,"Filament layer body contains no visible particle pixels");
  require(editor.properties.set_properties({{"node.enabled",true}}).ok,"Restore particle system");
  toggle();const auto native=capture("native-particles.png");
  require(editor.session.set_selection(system).ok && editor.properties.set_properties({{"node.enabled",false}}).ok,"Hide particles in native renderer");
  const auto native_hidden=capture("native-particles-hidden.png");
  require(differences(native,native_hidden)>100,"Native layer body contains no visible particle pixels");
  require(editor.properties.set_properties({{"node.enabled",true}}).ok,"Restore native particles");
  toggle();const auto restored=capture("filament-particles-restored.png");
  require(differences(filament,restored)<100,"Renderer switching changed particle composition");
  require(editor.timeline.set_current_frame(36).ok,"Advance animated particle system");
  const auto animated=capture("filament-particles-animated.png");
  require(differences(restored,animated)>100,"Particle animation did not update shared layer pixels");
  const auto saved=output.filePath("filament-particles-clean.vecto").toStdString();
  require(editor.session.save(saved).ok && editor.session.open(saved).ok && editor.timeline.set_current_frame(36).ok,
      "Save/reopen animated particle scene");
  require(differences(animated,capture("filament-particles-reopened.png"))<100,"Reopened particle scene changed pixels");
  require(window.canvas().metrics().interactive_readbacks==0,"Particle composition introduced interactive readbacks");
  require(editor.session.open(original).ok,"Restore fixture after particle qualification");
  window.sync_panels({});capture_source("filament-particle-fixture-restored.png");
  std::printf("Filament particle body visible_pixels=%zu native switching, animation and persistence passed\n",visible);
}
}
