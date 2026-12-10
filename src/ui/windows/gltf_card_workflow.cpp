#include "gltf_card_workflow.hpp"
#include "desktop_window.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/document_codec.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
namespace vecto_desktop {
namespace {
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
}
void qualify_filament_cards(VectoWindow& window,const QDir& output,vecto::core::Uuid layer,
    const std::function<void(const QString&)>& capture_source,const std::function<void()>& toggle) {
  using namespace vecto::core;
  auto& editor=window.editor();
  // Fit the card to this imported mesh in artboard spatial coordinates, so
  // the same proof works with the qualification fixture and original asset.
  SolidSourceCache sources;
  const auto gathers=vecto::solid::gather_layers_3d(editor.frame.scene(),editor.session.displayed_document(),{},&sources);
  std::array<double,3> low,high;low.fill(std::numeric_limits<double>::infinity());high.fill(-std::numeric_limits<double>::infinity());
  for(const auto& [unused,gather]:gathers) { (void)unused;
    for(const auto& object:gather.objects)if(object.gltf && object.gltf_bounds.valid)
      for(unsigned corner=0;corner<8;++corner) {
        const auto& b=object.gltf_bounds;
        const auto at=object.placement.map({corner&1?b.maximum[0]:b.minimum[0],corner&2?b.maximum[1]:b.minimum[1],corner&4?b.maximum[2]:b.minimum[2]});
        const std::array values{at.x,at.y,at.z};
        for(unsigned axis=0;axis<3;++axis){low[axis]=std::min(low[axis],values[axis]);high[axis]=std::max(high[axis],values[axis]);}
      }
  }
  require(std::isfinite(low[0]) && high[1]>low[1],"Spatial card proof needs nonempty mesh bounds");
  const double width=(high[0]-low[0])*.65,height=(high[1]-low[1])*.8;
  const double depth=std::max({high[2]-low[2],width,height});
  const double front=low[2]-.1*depth,back=high[2]+.1*depth;
  require(editor.session.set_selection(layer).ok && editor.creation.create_rectangle(CreationMode::child).ok,"Create spatial artwork card in native layer");
  const auto card=*editor.session.selection().primary;
  require(editor.properties.set_properties({
    {std::string(kSpatialEnabled),true},{std::string(kPrimitiveWidth),width},{std::string(kPrimitiveHeight),height},
    {"transform.position.x",(low[0]+high[0])*.5},{"transform.position.y",(low[1]+high[1])*.5},
    {"transform.position.z",front},{std::string(kBaseFillColor),Color{255,0,255,255}}}).ok,"Place opaque magenta card in front of mesh");
  window.sync_panels({});capture_source("filament-card-front.png");
  require(editor.properties.set_properties({{"transform.position.z",back}}).ok,"Move artwork card behind mesh");
  window.sync_panels({});capture_source("filament-card-behind.png");
  const QImage front_pixels(output.filePath("filament-card-front.png")),back_pixels(output.filePath("filament-card-behind.png")),base_pixels(output.filePath("filament-restored.png"));
  const auto magenta=[](QColor c){return c.red()>150 && c.blue()>150 && c.green()<100;};
  std::size_t occluded{};
  for(int y=0;y<front_pixels.height();++y)for(int x=0;x<front_pixels.width();++x) {
    const auto a=front_pixels.pixelColor(x,y),b=back_pixels.pixelColor(x,y),c=base_pixels.pixelColor(x,y);
    if(magenta(a) && !magenta(b) && std::abs(b.red()-c.red())+std::abs(b.green()-c.green())+std::abs(b.blue()-c.blue())<30)++occluded;
  }
  require(occluded>500,"Card does not share depth with imported mesh");
  require(editor.properties.set_properties({{"transform.position.z",front}}).ok &&
    editor.timeline.add_or_update_key("transform.position.z").ok,"Key spatial card front placement");
  require(editor.timeline.set_current_frame(24).ok &&
    editor.properties.set_properties({{"transform.position.z",back}}).ok &&
    editor.timeline.add_or_update_key("transform.position.z").ok,"Key spatial card rear placement");
  window.sync_panels({});capture_source("filament-card-keyed-back.png");
  require(editor.timeline.set_current_frame(12).ok,"Seek keyed card front placement");
  window.sync_panels({});capture_source("filament-card-keyed-front.png");
  const QImage keyed(output.filePath("filament-card-keyed-front.png"));
  std::size_t restored{};
  for(int y=0;y<keyed.height();++y)for(int x=0;x<keyed.width();++x)
    if(magenta(front_pixels.pixelColor(x,y)) && magenta(keyed.pixelColor(x,y)))++restored;
  require(restored>500,"Sampled card placement did not restore visible front pixels");
  require(editor.properties.set_properties({{std::string(kBaseFillColor),Color{0,255,255,128}}}).ok,"Edit card source colour and alpha");
  window.sync_panels({});capture_source("filament-card-translucent.png");
  const QImage translucent(output.filePath("filament-card-translucent.png"));
  std::size_t recolored{};
  for(int y=0;y<keyed.height();++y)for(int x=0;x<keyed.width();++x) {
    const auto a=keyed.pixelColor(x,y),b=translucent.pixelColor(x,y);
    if(magenta(a) && b.green()>a.green()+30 && b.red()+30<a.red())++recolored;
  }
  require(recolored>500,"Card source colour/alpha edit did not update GPU texture");
  const auto card_document=DocumentCodec::encode(editor.session.document());
  toggle();capture_source("path-traced-card.png");toggle();capture_source("filament-card-restored.png");
  require(DocumentCodec::encode(editor.session.document())==card_document,"Card renderer switch changed authored state");
  require(editor.timeline.set_current_frame(18).ok && editor.session.clear_selection().ok,"Inspect card intersecting animated mesh");
  window.sync_panels({});capture_source("filament-card-intersection.png");
  const auto inspection=output.filePath("filament-card-clean.vecto").toStdString();
  require(editor.session.save(inspection).ok && editor.session.open(inspection).ok,"Save and reopen spatial card scene");
  window.sync_panels({});capture_source("filament-card-reopened.png");
  require(window.canvas().metrics().interactive_readbacks==0,"Artwork cards introduced interactive readbacks");
  std::printf("Filament spatial cards occluded_pixels=%zu restored_pixels=%zu recolored_pixels=%zu\n",occluded,restored,recolored);
  if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CARD_OVERLAP_QUALIFY")) {
    // Keep cyan at a fixed depth while the red card changes sides. Both stay in
    // front of the mesh, so colour changes measure blend order rather than occlusion.
    require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(card).ok &&
        editor.properties.set_properties({{"transform.position.z",front}}).ok,"Hold cyan card depth at second key");
    require(editor.timeline.set_current_frame(12).ok && editor.session.set_selection(layer).ok &&
        editor.creation.create_rectangle(CreationMode::child).ok,"Create overlapping card in same depth region");
    const auto red=*editor.session.selection().primary;
    require(editor.properties.set_properties({
        {std::string(kSpatialEnabled),true},{std::string(kPrimitiveWidth),width},{std::string(kPrimitiveHeight),height},
        {"transform.position.x",(low[0]+high[0])*.5},{"transform.position.y",(low[1]+high[1])*.5},
        {"transform.position.z",front-.1*depth},{std::string(kBaseFillColor),Color{255,0,0,128}}}).ok &&
        editor.timeline.add_or_update_key("transform.position.z").ok,"Key red card in front of cyan");
    const auto capture=[&](const char* name) {
      require(editor.session.set_selection(std::vector<Uuid>{},std::nullopt,false).ok,"Clear card capture selection without history");window.sync_panels({});capture_source(name);
      return QImage(output.filePath(name));
    };
    const auto red_front=capture("filament-overlap-red-front.png");
    require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(red).ok &&
        editor.properties.set_properties({{"transform.position.z",front+.05*depth}}).ok &&
        editor.timeline.add_or_update_key("transform.position.z").ok,"Key red card behind cyan");
    const auto cyan_front=capture("filament-overlap-cyan-front.png");
    std::size_t ordered{};
    for(int y=0;y<red_front.height();++y)for(int x=0;x<red_front.width();++x) {
      const auto a=red_front.pixelColor(x,y),b=cyan_front.pixelColor(x,y);
      if(a.red()>b.red()+20 && a.green()+20<b.green() && a.blue()+20<b.blue())++ordered;
    }
    require(ordered>500,"Overlapping translucent cards did not blend in sampled camera-depth order");
    require(editor.timeline.set_current_frame(12).ok,"Resample red card front key");
    const auto resampled=capture("filament-overlap-resampled.png");
    const auto differences=[](const QImage& a,const QImage& b) {
      require(a.size()==b.size(),"Card capture dimensions changed");std::size_t count{};
      for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x) {
        const auto p=a.pixelColor(x,y),q=b.pixelColor(x,y);
        if(std::abs(p.red()-q.red())+std::abs(p.green()-q.green())+std::abs(p.blue()-q.blue())>6)++count;
      }
      return count;
    };
    require(differences(red_front,resampled)<100,"Animated card depth did not restore earlier composition");
    const auto before_reorder=DocumentCodec::encode(editor.session.document());
    require(editor.hierarchy.move_hierarchy({red},{editor.session.document().artboard().id,layer,0}).ok,"Reverse card hierarchy order");
    require(differences(red_front,capture("filament-overlap-reordered.png"))<100,"Card blend order followed hierarchy instead of camera depth");
    require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==before_reorder,"Undo card hierarchy reorder");
    require(differences(red_front,capture("filament-overlap-undo.png"))<100,"Card reorder undo changed depth composition");
    const auto overlap_file=output.filePath("filament-overlap-clean.vecto").toStdString();
    require(editor.session.save(overlap_file).ok && editor.session.open(overlap_file).ok &&
        editor.timeline.set_current_frame(12).ok,"Save/reopen overlapping animated cards");
    require(differences(red_front,capture("filament-overlap-reopened.png"))<100,"Reopened cards changed depth composition");
    require(window.canvas().metrics().interactive_readbacks==0,"Overlapping cards introduced interactive readbacks");
    if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CARD_INTERSECTION_QUALIFY")) {
      require(editor.session.set_selection(card).ok && editor.properties.set_properties({
          {std::string(kBaseFillColor),Color{0,255,255,255}}}).ok,"Make cyan intersection reference opaque");
      require(editor.session.set_selection(red).ok && editor.properties.set_properties({
          {"transform.position.z",front},{"transform.rotation.y",45.},
          {std::string(kBaseFillColor),Color{255,0,0,192}}}).ok &&
          editor.timeline.add_or_update_key("transform.rotation.y").ok,"Key red card intersecting cyan plane");
      const auto crossing=capture("filament-intersection-positive.png");
      const auto pink=[](QColor c){return c.red()>c.green()+40 && c.green()>60 && c.blue()>60;};
      const auto cyan=[](QColor c){return c.green()>c.red()+100 && c.blue()>c.red()+100;};
      std::size_t front_side{},back_side{};
      for(int y=0;y<crossing.height();++y)for(int x=0;x<crossing.width();++x) {
        front_side+=pink(crossing.pixelColor(x,y));back_side+=cyan(crossing.pixelColor(x,y));
      }
      require(front_side>100 && back_side>100,"Intersecting cards did not show both front and rear portions");
      const auto authored=DocumentCodec::encode(editor.session.document());
      toggle();const auto traced=capture("path-traced-intersection.png");toggle();
      require(DocumentCodec::encode(editor.session.document())==authored,"Intersection renderer switch changed authored state");
      std::size_t agreeing_front{},agreeing_back{};
      for(int y=0;y<crossing.height();++y)for(int x=0;x<crossing.width();++x) {
        agreeing_front+=pink(crossing.pixelColor(x,y)) && pink(traced.pixelColor(x,y));
        agreeing_back+=cyan(crossing.pixelColor(x,y)) && cyan(traced.pixelColor(x,y));
      }
      require(agreeing_front>100 && agreeing_back>100,"Filament intersection disagrees with native depth ordering");
      require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(red).ok &&
          editor.properties.set_properties({{"transform.position.z",front},{"transform.rotation.y",-45.}}).ok &&
          editor.timeline.add_or_update_key("transform.rotation.y").ok,"Key reversed card intersection");
      const auto reversed=capture("filament-intersection-negative.png");std::size_t front_to_back{},back_to_front{};
      for(int y=0;y<crossing.height();++y)for(int x=0;x<crossing.width();++x) {
        front_to_back+=pink(crossing.pixelColor(x,y)) && cyan(reversed.pixelColor(x,y));
        back_to_front+=cyan(crossing.pixelColor(x,y)) && pink(reversed.pixelColor(x,y));
      }
      require(front_to_back>100 && back_to_front>100,"Animated intersection did not reverse per-pixel card order");
      require(editor.timeline.set_current_frame(18).ok && editor.session.set_selection(red).ok &&
          editor.properties.set_properties({{"transform.rotation.y",0.}}).ok &&
          editor.timeline.add_or_update_key("transform.rotation.y").ok,"Key coplanar midpoint between intersecting poses");
      const auto coplanar=capture("filament-coplanar-red-front.png");
      const auto coplanar_document=DocumentCodec::encode(editor.session.document());
      toggle();const auto coplanar_traced=capture("path-traced-coplanar.png");toggle();
      require(DocumentCodec::encode(editor.session.document())==coplanar_document,"Coplanar renderer switch changed authored state");
      std::size_t agreeing_coplanar{};
      for(int y=0;y<coplanar.height();++y)for(int x=0;x<coplanar.width();++x)
        agreeing_coplanar+=pink(coplanar.pixelColor(x,y)) && pink(coplanar_traced.pixelColor(x,y));
      require(agreeing_coplanar>100,"Coplanar card painter order disagrees with native primary composition");
      require(editor.hierarchy.move_hierarchy({red},{editor.session.document().artboard().id,layer,0}).ok,"Move coplanar red card behind cyan");
      const auto coplanar_reordered=capture("filament-coplanar-cyan-front.png");std::size_t paint_order_changed{};
      for(int y=0;y<coplanar.height();++y)for(int x=0;x<coplanar.width();++x)
        paint_order_changed+=pink(coplanar.pixelColor(x,y)) && cyan(coplanar_reordered.pixelColor(x,y));
      require(paint_order_changed>100,"Coplanar cards did not follow hierarchy paint order");
      require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==coplanar_document,"Undo coplanar painter order");
      require(differences(coplanar,capture("filament-coplanar-undo.png"))<100,"Coplanar painter-order undo changed pixels");
      const auto coplanar_file=output.filePath("filament-coplanar-clean.vecto").toStdString();
      require(editor.session.save(coplanar_file).ok && editor.session.open(coplanar_file).ok &&
          editor.timeline.set_current_frame(18).ok,"Save/reopen coplanar animation midpoint");
      require(differences(coplanar,capture("filament-coplanar-reopened.png"))<100,"Reopened coplanar cards changed painter order");
      std::printf("Filament coplanar cards native_agreement=%zu reordered=%zu undo and persistence passed\n",agreeing_coplanar,paint_order_changed);
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CARD_STACK_QUALIFY")) {
        // Hold the existing red card planar for this stack's colour animation;
        // restore the saved two-card fixture before its remaining intersection checks.
        for(const auto frame:{12,24})require(editor.timeline.set_current_frame(frame).ok &&
            editor.session.set_selection(red).ok && editor.properties.set_properties({{"transform.rotation.y",0.}}).ok,"Hold stack cards coplanar");
        require(editor.timeline.set_current_frame(18).ok && editor.session.set_selection(layer).ok &&
            editor.creation.create_rectangle(CreationMode::child).ok,"Create third coplanar artwork card");
        const auto blue=*editor.session.selection().primary;
        require(editor.properties.set_properties({
            {std::string(kSpatialEnabled),true},{std::string(kPrimitiveWidth),width},{std::string(kPrimitiveHeight),height},
            {"transform.position.x",(low[0]+high[0])*.5},{"transform.position.y",(low[1]+high[1])*.5},
            {"transform.position.z",front},{std::string(kBaseFillColor),Color{0,0,255,192}}}).ok &&
            editor.timeline.add_or_update_key(std::string(kBaseFillColor)).ok,"Key blue card on top of coplanar stack");
        const auto stacked=capture("filament-stack-blue-front.png");
        const auto blue_tint=[](QColor c){return c.blue()>c.red()+60 && c.blue()>c.green()+60;};
        const auto stack_document=DocumentCodec::encode(editor.session.document());
        toggle();const auto stack_traced=capture("path-traced-stack.png");toggle();
        require(DocumentCodec::encode(editor.session.document())==stack_document,"Stack renderer switch changed authored state");
        std::size_t stack_agreement{};
        for(int y=0;y<stacked.height();++y)for(int x=0;x<stacked.width();++x)
          stack_agreement+=blue_tint(stacked.pixelColor(x,y)) && blue_tint(stack_traced.pixelColor(x,y));
        require(stack_agreement>100,"Three-card stack order disagrees with native primary composition");
        require(editor.hierarchy.move_hierarchy({blue},{editor.session.document().artboard().id,layer,0}).ok,"Move blue card behind coplanar stack");
        const auto stack_reordered=capture("filament-stack-reordered.png");std::size_t stack_changed{};
        for(int y=0;y<stacked.height();++y)for(int x=0;x<stacked.width();++x)
          stack_changed+=blue_tint(stacked.pixelColor(x,y)) && pink(stack_reordered.pixelColor(x,y));
        require(stack_changed>100,"Three-card stack did not follow hierarchy painter order");
        require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==stack_document,"Undo three-card stack reorder");
        require(differences(stacked,capture("filament-stack-undo.png"))<100,"Stack reorder undo changed pixels");
        require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(blue).ok &&
            editor.properties.set_properties({{std::string(kBaseFillColor),Color{255,255,0,192}}}).ok &&
            editor.timeline.add_or_update_key(std::string(kBaseFillColor)).ok,"Key yellow stack colour");
        const auto yellow=capture("filament-stack-yellow-key.png");std::size_t animated_stack{};
        for(int y=0;y<stacked.height();++y)for(int x=0;x<stacked.width();++x) {
          const auto c=yellow.pixelColor(x,y);
          animated_stack+=blue_tint(stacked.pixelColor(x,y)) && c.red()>c.blue()+60 && c.green()>c.blue()+60;
        }
        require(animated_stack>100,"Sampled stack colour did not update composed pixels");
        require(editor.timeline.set_current_frame(18).ok,"Resample blue stack key");
        require(differences(stacked,capture("filament-stack-resampled.png"))<100,"Stack key resampling changed painter order");
        const auto stack_file=output.filePath("filament-stack-clean.vecto").toStdString();
        require(editor.session.save(stack_file).ok && editor.session.open(stack_file).ok &&
            editor.timeline.set_current_frame(18).ok,"Save/reopen coplanar card stack");
        require(differences(stacked,capture("filament-stack-reopened.png"))<100,"Reopened stack changed composed pixels");
        require(window.canvas().metrics().interactive_readbacks==0,"Coplanar stack introduced interactive readbacks");
        if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CARD_STACK_DEPTH_QUALIFY")) {
          require(editor.session.set_selection(blue).ok && editor.properties.set_properties({{"transform.position.z",front-.1*depth}}).ok &&
              editor.timeline.add_or_update_key("transform.position.z").ok,"Key card in front of coplanar stack");
          const auto depth_front=capture("filament-stack-depth-front.png");
          const auto depth_document=DocumentCodec::encode(editor.session.document());
          toggle();const auto depth_traced=capture("path-traced-stack-depth.png");toggle();
          require(DocumentCodec::encode(editor.session.document())==depth_document,"Depth-stack renderer switch changed authored state");
          std::size_t depth_agreement{};
          for(int y=0;y<depth_front.height();++y)for(int x=0;x<depth_front.width();++x)
            depth_agreement+=blue_tint(depth_front.pixelColor(x,y)) && blue_tint(depth_traced.pixelColor(x,y));
          require(depth_agreement>100,"Separated card/stack order disagrees with native primary composition");
          require(editor.hierarchy.move_hierarchy({blue},{editor.session.document().artboard().id,layer,0}).ok,"Move nearer card behind stack in hierarchy");
          require(differences(depth_front,capture("filament-stack-depth-reordered.png"))<100,"Hierarchy order overrode separate card depth");
          require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==depth_document,"Undo depth-stack hierarchy reorder");
          require(differences(depth_front,capture("filament-stack-depth-undo.png"))<100,"Depth-stack reorder undo changed pixels");
          require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(blue).ok &&
              editor.properties.set_properties({{"transform.position.z",front+.05*depth}}).ok &&
              editor.timeline.add_or_update_key("transform.position.z").ok,"Key card behind coplanar stack");
          const auto depth_back=capture("filament-stack-depth-back.png");std::size_t depth_changed{};
          for(int y=0;y<depth_front.height();++y)for(int x=0;x<depth_front.width();++x)
            depth_changed+=blue_tint(depth_front.pixelColor(x,y)) && pink(depth_back.pixelColor(x,y));
          require(depth_changed>100,"Sampled card depth did not move behind coplanar stack");
          require(editor.timeline.set_current_frame(21).ok && editor.session.set_selection(blue).ok &&
              editor.properties.set_properties({{"transform.position.z",front}}).ok &&
              editor.timeline.add_or_update_key("transform.position.z").ok,"Key card crossing the stack plane");
          capture("filament-stack-depth-coplanar.png");
          require(editor.timeline.set_current_frame(18).ok,"Resample card in front of stack");
          require(differences(depth_front,capture("filament-stack-depth-resampled.png"))<100,"Resampling did not restore card/stack composition");
          const auto depth_file=output.filePath("filament-stack-depth-clean.vecto").toStdString();
          require(editor.session.save(depth_file).ok && editor.session.open(depth_file).ok &&
              editor.timeline.set_current_frame(18).ok,"Save/reopen separated stack groups");
          require(differences(depth_front,capture("filament-stack-depth-reopened.png"))<100,"Reopened stack groups changed depth composition");
          require(window.canvas().metrics().interactive_readbacks==0,"Stack depth grouping introduced interactive readbacks");
          std::printf("Filament stack depth groups native_agreement=%zu depth_changed=%zu animation, undo and persistence passed\n",depth_agreement,depth_changed);
        }
        if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CARD_OPACITY_QUALIFY")) {
          require(editor.session.open(stack_file).ok && editor.timeline.set_current_frame(18).ok &&
              editor.session.set_selection(blue).ok,"Restore stack for authored card opacity");
          require(editor.properties.set_properties({{std::string(kNodeOpacity),.5}}).ok,
              "Edit artwork card authored opacity");
          const auto half=capture("filament-card-opacity-half.png");
          require(differences(stacked,half)>500,"Authored card opacity did not affect Filament pixels");
          require(editor.session.undo().ok,"Undo card opacity");
          require(differences(stacked,capture("filament-card-opacity-undo.png"))<100,"Card opacity undo changed pixels");
          require(editor.session.redo().ok && editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,
              "Redo and key half card opacity");
          const auto opacity_document=DocumentCodec::encode(editor.session.document());
          toggle();const auto half_traced=capture("path-traced-card-opacity-half.png");toggle();
          require(DocumentCodec::encode(editor.session.document())==opacity_document,"Opacity renderer switch changed authored state");
          std::size_t opacity_agreement{};
          for(int y=0;y<half.height();++y)for(int x=0;x<half.width();++x) {
            const auto full=stacked.pixelColor(x,y),a=half.pixelColor(x,y),b=half_traced.pixelColor(x,y);
            opacity_agreement+=blue_tint(full) && full.blue()-full.red()>a.blue()-a.red()+20 &&
                std::abs(a.blue()-b.blue())+std::abs(a.red()-b.red())+std::abs(a.green()-b.green())<50;
          }
          require(opacity_agreement>100,"Authored card opacity disagrees with native composition");
          require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(blue).ok && editor.properties.set_properties({
              {std::string(kNodeOpacity),1.},{std::string(kBaseFillColor),Color{0,0,255,192}}}).ok &&
              editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,"Key full authored card opacity");
          require(differences(half,capture("filament-card-opacity-full.png"))>500,"Animated card opacity did not change pixels");
          require(editor.timeline.set_current_frame(18).ok,"Resample half card opacity");
          require(differences(half,capture("filament-card-opacity-resampled.png"))<100,"Card opacity resampling changed pixels");
          const auto opacity_file=output.filePath("filament-card-opacity-clean.vecto").toStdString();
          require(editor.session.save(opacity_file).ok && editor.session.open(opacity_file).ok &&
              editor.timeline.set_current_frame(18).ok,"Save/reopen animated card opacity");
          require(differences(half,capture("filament-card-opacity-reopened.png"))<100,"Reopened card opacity changed pixels");
          require(window.canvas().metrics().interactive_readbacks==0,"Card opacity introduced interactive readbacks");
          std::printf("Filament authored card opacity native_agreement=%zu animation, undo and persistence passed\n",opacity_agreement);
        }
        if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CARD_MULTI_INTERSECTION_QUALIFY")) {
          require(editor.session.open(stack_file).ok && editor.timeline.set_current_frame(18).ok,
              "Restore three-card fixture for intersecting planes");
          require(editor.session.set_selection(red).ok && editor.properties.set_properties({{"transform.rotation.y",45.}}).ok &&
              editor.timeline.add_or_update_key("transform.rotation.y").ok,"Key intersecting red plane");
          require(editor.session.set_selection(blue).ok && editor.properties.set_properties({{"transform.rotation.x",45.}}).ok &&
              editor.timeline.add_or_update_key("transform.rotation.x").ok,"Key intersecting blue plane");
          const auto multi=capture("filament-multi-intersection.png");
          const auto multi_document=DocumentCodec::encode(editor.session.document());
          toggle();const auto multi_traced=capture("path-traced-multi-intersection.png");toggle();
          require(DocumentCodec::encode(editor.session.document())==multi_document,"Multi-plane renderer switch changed authored state");
          const auto tint=[](QColor c) {
            if(c.blue()>c.red()+60 && c.blue()>c.green()+60)return 1;
            if(c.red()>c.green()+40 && c.red()>c.blue()+40)return 2;
            if(c.green()>c.red()+100 && c.blue()>c.red()+100)return 3;
            return 0;
          };
          std::array<std::size_t,4> agreement{};
          for(int y=0;y<multi.height();++y)for(int x=0;x<multi.width();++x) {
            const auto kind=tint(multi.pixelColor(x,y));
            if(kind && kind==tint(multi_traced.pixelColor(x,y)))++agreement[static_cast<std::size_t>(kind)];
          }
          require(agreement[1]>100 && agreement[2]>100 && agreement[3]>100,
              "Three intersecting planes disagree with native per-pixel ordering");
          require(editor.hierarchy.move_hierarchy({blue},{editor.session.document().artboard().id,layer,0}).ok,
              "Reorder intersecting blue card in hierarchy");
          require(differences(multi,capture("filament-multi-intersection-reordered.png"))<100,
              "Three-plane partition depends on hierarchy order");
          require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==multi_document,
              "Undo three-plane hierarchy reorder");
          require(differences(multi,capture("filament-multi-intersection-undo.png"))<100,"Three-plane reorder undo changed pixels");
          require(editor.timeline.set_current_frame(24).ok && editor.session.set_selection(red).ok &&
              editor.properties.set_properties({{"transform.rotation.y",-45.}}).ok &&
              editor.timeline.add_or_update_key("transform.rotation.y").ok,"Key reversed red intersection");
          require(editor.session.set_selection(blue).ok && editor.properties.set_properties({
              {"transform.rotation.x",-45.},{std::string(kBaseFillColor),Color{0,0,255,192}}}).ok &&
              editor.timeline.add_or_update_key("transform.rotation.x").ok,"Key reversed blue intersection");
          const auto multi_reverse=capture("filament-multi-intersection-reversed.png");
          require(differences(multi,multi_reverse)>500,"Animated three-plane intersection did not change visible ordering");
          require(editor.timeline.set_current_frame(18).ok,"Resample three-plane intersection");
          require(differences(multi,capture("filament-multi-intersection-resampled.png"))<100,
              "Resampling did not restore three-plane composition");
          const auto multi_file=output.filePath("filament-multi-intersection-clean.vecto").toStdString();
          require(editor.session.save(multi_file).ok && editor.session.open(multi_file).ok &&
              editor.timeline.set_current_frame(18).ok,"Save/reopen three-plane intersection");
          require(differences(multi,capture("filament-multi-intersection-reopened.png"))<100,
              "Reopened three-plane intersection changed composition");
          require(window.canvas().metrics().interactive_readbacks==0,"Three-plane intersection introduced interactive readbacks");
          std::printf("Filament three-plane intersection native_agreement=%zu/%zu/%zu animation, undo and persistence passed\n",
              agreement[1],agreement[2],agreement[3]);
        }
        require(editor.session.open(coplanar_file).ok,"Restore two-card intersection fixture");window.sync_panels({});
        std::printf("Filament coplanar stack native_agreement=%zu reordered=%zu animated=%zu undo and persistence passed\n",stack_agreement,stack_changed,animated_stack);
      }
      require(editor.timeline.set_current_frame(12).ok,"Resample positive card intersection");
      require(differences(crossing,capture("filament-intersection-resampled.png"))<100,"Resampling did not restore card partition");
      const auto before_move=DocumentCodec::encode(editor.session.document());
      require(editor.hierarchy.move_hierarchy({red},{editor.session.document().artboard().id,layer,0}).ok,"Reverse intersecting card hierarchy");
      require(differences(crossing,capture("filament-intersection-reordered.png"))<100,"Partition depends on card hierarchy order");
      require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==before_move,"Undo intersecting card hierarchy");
      const auto intersect_file=output.filePath("filament-intersection-clean.vecto").toStdString();
      require(editor.session.save(intersect_file).ok && editor.session.open(intersect_file).ok &&
          editor.timeline.set_current_frame(12).ok,"Save/reopen intersecting cards");
      require(differences(crossing,capture("filament-intersection-reopened.png"))<100,"Reopened intersecting cards changed pixels");
      require(window.canvas().metrics().interactive_readbacks==0,"Card partition introduced interactive readbacks");
      std::printf("Filament intersecting cards front=%zu back=%zu swapped=%zu/%zu animation, switching and persistence passed\n",front_side,back_side,front_to_back,back_to_front);
    }
    require(editor.session.open(inspection).ok,"Restore single-card fixture for retained switching checks");window.sync_panels({});capture_source("filament-overlap-restored.png");
    std::printf("Filament same-region cards ordered_pixels=%zu animation, hierarchy undo and persistence passed\n",ordered);
  }

}
}
