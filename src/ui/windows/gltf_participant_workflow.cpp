#include "gltf_participant_workflow.hpp"
#include "desktop_window.hpp"
#include "gltf_link_job.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <bit>
#include <cstdint>
#include <chrono>
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/solid_intent.hpp"
#include <QtCore/qfloat16.h>
#include <QCoreApplication>
#include <QEventLoop>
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
}
void qualify_filament_participant(VectoWindow& window,const QDir& output,vecto::core::Uuid layer,vecto::core::Uuid original,
    const std::function<void(const QString&)>& capture_source,const std::function<void()>& toggle) {
  using namespace vecto::core;auto& editor=window.editor();
  for(float value:std::array{0.f,1.f,.5f,.1234567f,1.e-8f,std::numeric_limits<float>::denorm_min()}) {
    const auto bits=std::bit_cast<std::uint32_t>(value);
    const auto a=std::uint32_t(float(qfloat16(float(bits&2047u))));
    const auto b=std::uint32_t(float(qfloat16(float((bits>>11)&2047u))));
    const auto c=std::uint32_t(float(qfloat16(float(bits>>22))));
    require((a|(b<<11)|(c<<22))==bits,"DEPTH32F chunk transport lost exact F16 integer precision");
  }
  const auto path=qEnvironmentVariable("VECTO_GLTF_PARTICIPANT_OPAQUE_SOURCE");require(!path.isEmpty(),"Catcher proof requires the planar opaque glTF fixture");
  const auto original_file=output.filePath("participant-original.vecto").toStdString();require(editor.session.save(original_file).ok,"Save original catcher proof scene");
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
  const auto prefix_top=patch(0,Color{210,90,50,255}),prefix_bottom=patch(.5,Color{40,170,220,255});
  ImageIntent request;request.locator=path.toStdString();request.relative_path=false;
  auto prepared=vecto::ui::windows::prepare_gltf_reference(std::move(request),true,{});select(layer);
  require(editor.images.place_images({prepared.intent},CreationMode::child).ok,"Place opaque glTF catcher caster");const auto caster=*editor.session.selection().primary;
  const double scale=w/(2*gltf_source_to_spatial().m[0]);
  require(editor.properties.set_properties({{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z},
      {"transform.scale.x",scale},{"transform.scale.y",scale},{"transform.scale.z",scale}}).ok,"Fit opaque glTF caster");
  const auto crop_capture=[&](const QImage& pixels){
    const auto& board=editor.session.document().artboard();const auto world=affine_from(board.transform);const double ratio=double(pixels.width())/window.canvas().width();
    double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
    for(const auto p:std::array<Point,4>{{{0,0},{board.width,0},{0,board.height},{board.width,board.height}}}){const auto view=window.canvas().view_point_for_world(transform_point(world,p));left=std::min(left,view.x()*ratio);right=std::max(right,view.x()*ratio);top=std::min(top,view.y()*ratio);bottom=std::max(bottom,view.y()*ratio);}
    const auto film=QRectF(left,top,right-left,bottom-top).toAlignedRect().intersected(pixels.rect());require(!film.isEmpty(),"Catcher proof artboard outside viewport");return pixels.copy(film);
  };
  const auto capture=[&](const QString& name){
    require(editor.session.set_selection({},std::nullopt,false).ok,"Clear catcher proof overlays");window.sync_panels({});capture_source(name);return crop_capture(QImage(output.filePath(name)));
  };

  select(layer);require(editor.properties.set_properties({{std::string(kSpatialEnabled),false}}).ok,"Keep participant prefix flat");
  const auto opacity=[&](double value){select(caster);require(editor.properties.set_properties({{std::string(kNodeOpacity),value}}).ok,"Set whole mesh opacity");};
  opacity(0);const auto base=capture("participant-prefix.png");
  std::array<std::size_t,2> prefix_pixels{};
  for(int py=0;py<base.height();++py)for(int px=0;px<base.width();++px){const auto c=base.pixelColor(px,py);
    prefix_pixels[0]+=std::abs(c.red()-210)<4 && std::abs(c.green()-90)<4 && std::abs(c.blue()-50)<4;
    prefix_pixels[1]+=std::abs(c.red()-40)<4 && std::abs(c.green()-170)<4 && std::abs(c.blue()-220)<4;}
  require(prefix_pixels[0]>100 && prefix_pixels[1]>100,"Participant baseline must contain both asymmetric prefix colors");opacity(1);const auto opaque=capture("participant-opaque.png");
  const auto oracle=[&](const QImage& image,bool multiply){std::size_t count{},correct{};
    for(int py=2;py<base.height()-2;++py)for(int px=2;px<base.width()-2;++px){const auto b=base.pixelColor(px,py),o=opaque.pixelColor(px,py),a=image.pixelColor(px,py);
      if(o.red()<250 || o.green()>5 || o.blue()>5 || b.red()==255 || b.green()<30 || b.blue()<30)continue;
      const std::array bg{linear(b.red()),linear(b.green()),linear(b.blue())},actual{linear(a.red()),linear(a.green()),linear(a.blue())};
      const std::array expected{multiply?bg[0]:(1+bg[0])*.5,bg[1]*.5,bg[2]*.5};++count;
      correct+=std::abs(actual[0]-expected[0])<.025 && std::abs(actual[1]-expected[1])<.025 && std::abs(actual[2]-expected[2])<.025;
    }
    std::printf("Filament whole-participant %s pixels=%zu correct=%zu\n",multiply?"multiply":"opacity",count,correct);
    require(count>100 && correct*100>count*98,"Whole-participant composition differs from analytic linear oracle");
  };
  require(editor.timeline.set_current_frame(0).ok,"Set participant key time");opacity(1);require(editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,"Key full participant opacity");
  require(editor.timeline.set_current_frame(12).ok,"Set participant half-opacity key time");opacity(.5);require(editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,"Key half participant opacity");
  const auto half=capture("participant-half.png");oracle(half,false);
  select(caster);require(editor.properties.set_properties({{std::string(kNodeBlendMode),std::string("multiply")}}).ok,"Set participant Multiply");oracle(capture("participant-multiply.png"),true);
  require(editor.session.undo().ok,"Undo participant blend");oracle(capture("participant-blend-undo.png"),false);
  const auto file=output.filePath("participant-keyed.vecto").toStdString();require(editor.session.save(file).ok && editor.session.open(file).ok && editor.timeline.set_current_frame(12).ok,"Reopen animated participant composition");window.sync_panels({});oracle(capture("participant-reopened.png"),false);
  require(editor.timeline.set_current_frame(0).ok,"Resample full participant opacity");require(differences(opaque,capture("participant-key-zero.png"))<20,"Participant opacity animation failed after reopen");
  require(editor.timeline.set_current_frame(12).ok,"Set Erase participant time");
  enabled(caster,false);enabled(prefix_top,false);enabled(prefix_bottom,false);
  const auto empty=capture("participant-empty-backdrop.png");
  enabled(prefix_top,true);enabled(prefix_bottom,true);enabled(caster,true);select(caster);
  require(editor.properties.set_properties({{std::string(kNodeBlendMode),std::string("erase")}}).ok,"Set participant Erase");
  const auto erased=capture("participant-erase.png");std::size_t erase_count{},erase_correct{};
  for(int py=2;py<base.height()-2;++py)for(int px=2;px<base.width()-2;++px) {
    const auto b=base.pixelColor(px,py),o=opaque.pixelColor(px,py),e=empty.pixelColor(px,py),a=erased.pixelColor(px,py);
    if(o.red()<250 || o.green()>5 || o.blue()>5 || b.red()==255 || b.green()<30 || b.blue()<30)continue;
    const std::array expected{(linear(b.red())+linear(e.red()))*.5,(linear(b.green())+linear(e.green()))*.5,(linear(b.blue())+linear(e.blue()))*.5};
    ++erase_count;erase_correct+=std::abs(linear(a.red())-expected[0])<.025 && std::abs(linear(a.green())-expected[1])<.025 && std::abs(linear(a.blue())-expected[2])<.025;
  }
  std::printf("Filament whole-participant erase pixels=%zu correct=%zu\n",erase_count,erase_correct);
  require(erase_count>100 && erase_correct*100>erase_count*98,"Participant Erase did not preserve signed alpha delta");
  select(caster);require(editor.properties.set_properties({{std::string(kNodeBlendMode),std::string("normal")}}).ok,"Restore participant normal blend");
  require(editor.timeline.set_current_frame(12).ok,"Set crossing participant time");select(layer);
  require(editor.creation.create_rectangle(CreationMode::child).ok,"Create crossing spatial card");const auto card=*editor.session.selection().primary;
  require(editor.properties.set_properties({{std::string(kSpatialEnabled),true},{std::string(kPrimitiveWidth),w},{std::string(kPrimitiveHeight),w},
      {std::string(kBaseFillColor),Color{0,0,255,255}},{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z},{"transform.rotation.y",45.}}).ok,"Place crossing blue card");
  require(editor.session.document().parent_of(card)==std::optional{layer},"Crossing card escaped intended layer");
  opacity(0);const auto card_only=capture("participant-crossing-card.png");opacity(1);const auto crossing_opaque=capture("participant-crossing-opaque.png");opacity(.5);const auto crossing_half=capture("participant-crossing-half.png");
  std::array<std::size_t,2> overlap{},correct{};
  for(int py=2;py<opaque.height()-2;++py)for(int px=2;px<opaque.width()-2;++px) {
    const auto mesh=opaque.pixelColor(px,py),blue=card_only.pixelColor(px,py),order=crossing_opaque.pixelColor(px,py),sample=crossing_half.pixelColor(px,py);
    if(mesh.red()<250 || mesh.green()>5 || mesh.blue()>5 || blue.red()>5 || blue.green()>5 || blue.blue()<250)continue;
    if(order.red()>250 && order.green()<5 && order.blue()<5){++overlap[0];correct[0]+=std::abs(linear(sample.red())-.5)<.025 && sample.green()<8 && std::abs(linear(sample.blue())-.5)<.025;}
    else if(order.blue()>250 && order.red()<5 && order.green()<5){++overlap[1];correct[1]+=sample.blue()>248 && sample.red()<8 && sample.green()<8;}
  }
  std::printf("Filament crossing participant meshfront=%zu/%zu cardfront=%zu/%zu\n",correct[0],overlap[0],correct[1],overlap[1]);
  require(overlap[0]>100 && overlap[1]>100 && correct[0]*100>overlap[0]*98 && correct[1]*100>overlap[1]*98,"Crossing participant opacity did not follow per-pixel shared depth");
  if(qEnvironmentVariableIsSet("VECTO_FILAMENT_ALPHA_COST")) {
    // Low-count mode measures estimator cost/mean coverage. The progressive
    // proof uses the default full ceiling and actual FIFO presentation feedback.
    const bool progressive=qEnvironmentVariableIsSet("VECTO_FILAMENT_PROGRESSIVE_PROOF");
    const unsigned samples=progressive?1024:64;
    require(!progressive || qEnvironmentVariableIsSet("VECTO_GLTF_DESKTOP_TIMING"),"Progressive proof requires actual FIFO completion feedback");
    enabled(card,false);enabled(caster,false);select(layer);
    require(editor.properties.set_properties({{std::string(kLayer3DSamples),double(samples)}}).ok,"Set diagnostic coverage sample count");
    const auto coverage_oracle=[&](const QImage& reference,const QImage& sampled,double coverage,const char* label){
      std::array<double,3> error{};double squared{};std::size_t count{};
      for(int py=4;py<base.height()-4;++py)for(int px=4;px<base.width()-4;++px){
        const auto b=base.pixelColor(px,py),o=reference.pixelColor(px,py),a=sampled.pixelColor(px,py);
        const std::array bg{linear(b.red()),linear(b.green()),linear(b.blue())},ref{linear(o.red()),linear(o.green()),linear(o.blue())},actual{linear(a.red()),linear(a.green()),linear(a.blue())};
        if(std::abs(ref[0]-bg[0])+std::abs(ref[1]-bg[1])+std::abs(ref[2]-bg[2])<.2)continue;
        // Exclude geometry and flat-prefix edges from the coverage estimator.
        bool interior=true;for(const auto delta:std::array<QPoint,4>{{{-3,0},{3,0},{0,-3},{0,3}}}) {
          const auto q=reference.pixelColor(px+delta.x(),py+delta.y()),r=base.pixelColor(px+delta.x(),py+delta.y());
          interior&=std::abs(q.red()-o.red())+std::abs(q.green()-o.green())+std::abs(q.blue()-o.blue())<8 &&
              std::abs(r.red()-b.red())+std::abs(r.green()-b.green())+std::abs(r.blue()-b.blue())<8;
        }
        if(!interior)continue;++count;
        for(unsigned c=0;c<3;++c){const double e=actual[c]-(bg[c]+coverage*(ref[c]-bg[c]));error[c]+=e;squared+=e*e;}
      }
      require(count>100,"Coverage oracle has no stable interior pixels");
      std::printf("Filament coverage %s samples=%u pixels=%zu mean_error=%g,%g,%g rms=%g\n",label,samples,count,error[0]/count,error[1]/count,error[2]/count,std::sqrt(squared/(3*count)));
      require(std::abs(error[0]/count)<.01 && std::abs(error[1]/count)<.01 && std::abs(error[2]/count)<.01,"Stochastic participant coverage mean differs from analytic oracle");
    };
    const auto timed_capture=[&](const QString& name,const QImage& reference,double coverage,const char* label,std::function<double()> cancel={}){
      auto& canvas=window.canvas();require(editor.session.clear_selection().ok,"Clear progressive proof overlays");window.sync_panels({});
      const auto begin=std::chrono::steady_clock::now();
      const auto elapsed=[&]{return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();};
      if(progressive) {
        std::uint64_t first_current{};
        const auto observer=std::shared_ptr<void>(nullptr,[&](void*){canvas.observe_presentation_submissions({});});
        canvas.observe_presentation_submissions([&](std::uint64_t id){if(!first_current && canvas.native_layers_ready(false))first_current=id;});
        canvas.submit_scene();
        while(!first_current || canvas.presentation_feedback().completed<first_current) {
          require(elapsed()<60000,"Progressive first-current FIFO completion deadline");QCoreApplication::processEvents(QEventLoop::AllEvents,1);
        }
        require(!canvas.native_layers_ready(),"Progressive display was withheld until final convergence");
        const double first_ms=elapsed();canvas.enable_diagnostic_capture(true);canvas.submit_scene();
        const auto first=canvas.consume_diagnostic_frame();canvas.enable_diagnostic_capture(false);
        require(first.has_value(),"Progressive first-current capture unavailable");
        const QImage pixels(first->bgra_pixels.data(),int(first->width),int(first->height),int(first->width*4),QImage::Format_ARGB32_Premultiplied);
        require(pixels.save(output.filePath(name.chopped(4)+"-first.png")),"Save progressive first-current pixels");
        coverage_oracle(reference,crop_capture(pixels),coverage,label);
        std::printf("Filament progressive presented file=%s samples=%u fifo=%llu first_ms=%.3f\n",name.toUtf8().constData(),samples,static_cast<unsigned long long>(first_current),first_ms);
        if(cancel) {
          first_current=0;const double fresh_coverage=cancel();require(editor.session.clear_selection().ok,"Clear cancelled-pose overlays");window.sync_panels({});canvas.submit_scene();
          while(!first_current || canvas.presentation_feedback().completed<first_current) {
            require(elapsed()<60000,"Cancelled pose first-current FIFO deadline");QCoreApplication::processEvents(QEventLoop::AllEvents,1);
          }
          require(!canvas.native_layers_ready(),"Cancelled pose display waited for final convergence");
          canvas.enable_diagnostic_capture(true);canvas.submit_scene();const auto fresh=canvas.consume_diagnostic_frame();canvas.enable_diagnostic_capture(false);
          require(fresh.has_value(),"Cancelled pose first-current capture unavailable");
          const QImage fresh_pixels(fresh->bgra_pixels.data(),int(fresh->width),int(fresh->height),int(fresh->width*4),QImage::Format_ARGB32_Premultiplied);
          require(fresh_pixels.save(output.filePath(name.chopped(4)+"-cancelled-first.png")),"Save cancelled pose first-current pixels");
          coverage_oracle(reference,crop_capture(fresh_pixels),fresh_coverage,"cancelled-first");
        }
      }
      auto pixels=capture(name);
      std::printf("Filament coverage convergence file=%s samples=%u elapsed_ms=%.3f\n",name.toUtf8().constData(),samples,elapsed());return pixels;
    };
    ImageIntent alpha_request;alpha_request.locator=qEnvironmentVariable("VECTO_GLTF_PLANAR_ALPHA_SOURCE").toStdString();alpha_request.relative_path=false;
    require(!alpha_request.locator.empty(),"Coverage proof requires planar alpha .45 fixture");
    auto alpha_source=vecto::ui::windows::prepare_gltf_reference(std::move(alpha_request),true,{});select(layer);
    require(editor.images.place_images({alpha_source.intent},CreationMode::child).ok,"Place GLTF coverage fixture");const auto alpha_owner=*editor.session.selection().primary;
    require(editor.properties.set_properties({{"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z},
        {"transform.scale.x",scale},{"transform.scale.y",scale},{"transform.scale.z",scale},{std::string(kNodeOpacity),.5}}).ok,"Place half-opacity alpha participant");
    const auto alpha=timed_capture(QString("participant-alpha-%1.png").arg(samples),opaque,.225,"gltf-alpha-first",[&]{select(alpha_owner);require_action(editor.properties.set_properties({{std::string(kNodeOpacity),.25}}),"Cancel refining pose with new participant opacity");return .1125;});
    coverage_oracle(opaque,alpha,progressive?.1125:.225,"gltf-alpha-outer-opacity");enabled(alpha_owner,false);select(layer);
    require(editor.creation.create_rectangle(CreationMode::child).ok,"Create native coverage solid");const auto native=*editor.session.selection().primary;
    require(editor.properties.set_properties({{std::string(kPrimitiveWidth),w},{std::string(kPrimitiveHeight),w},{std::string(kBaseFillColor),Color{255,0,0,255}},
        {"transform.position.x",x},{"transform.position.y",y},{"transform.position.z",z}}).ok,"Place native coverage solid");
    require(editor.solids.make_3d().ok,"Extrude native coverage fixture");select(native);
    require_action(editor.properties.set_properties({{std::string(kSolidDepth),w*.15},{std::string(kSolidBevelRadius),0.},
        {std::string(kSolidBaseColor),Color{1.,0.,0.,1.,ColorSpace::linear_srgb}}}),"Set opaque native participant material");
    require_action(editor.properties.set_properties({{std::string(kNodeOpacity),.5}}),"Set native whole-participant opacity");
    const auto native_opaque=capture("participant-native-opaque.png");select(native);
    require(editor.properties.set_properties({{std::string(kSolidBaseColor),Color{1.,0.,0.,.45,ColorSpace::linear_srgb}}}).ok,"Set native first-hit coverage");
    coverage_oracle(native_opaque,timed_capture(QString("participant-native-alpha-%1.png").arg(samples),native_opaque,.45,"native-first"),.45,"native-first-hit");
    if(qEnvironmentVariableIsSet("VECTO_FILAMENT_PROGRESSIVE_REGIONS_PROOF")) {
      require(!progressive,"Keep full-ceiling first-present and combined-region proofs separate");
      enabled(native,false);enabled(alpha_owner,false);select(alpha_owner);
      require_action(editor.properties.set_properties({{std::string(kNodeOpacity),.5}}),"Restore regional alpha opacity");
      const auto board=editor.session.document().artboard();require(board.output_camera.has_value(),"Regional lens proof needs output camera");
      select(layer);require(editor.creation.create_rectangle(CreationMode::child).ok,"Create translucent region separator");const auto middle=*editor.session.selection().primary;
      const auto bounds=transformed_bounds(Rect{0,0,board.width,board.height},*parent_inverse);
      require_action(editor.properties.set_properties({{std::string(kSpatialEnabled),false},{std::string(kPrimitiveWidth),bounds.width},{std::string(kPrimitiveHeight),bounds.height},
          {"transform.position.x",bounds.x+bounds.width*.5},{"transform.position.y",bounds.y+bounds.height*.5},{std::string(kBaseFillColor),Color{0.,1.,1.,.5,ColorSpace::linear_srgb}}}),"Place flat cyan region separator");
      require(editor.hierarchy.duplicate_hierarchy({alpha_owner},{board.id,layer,0}).ok,"Duplicate stochastic region participant");const auto upper=*editor.session.selection().primary;
      const auto place=[&](Uuid id,std::size_t at){require(editor.hierarchy.move_hierarchy({id},{board.id,layer,at}).ok,"Order progressive depth regions");};
      place(prefix_top,0);place(prefix_bottom,1);place(alpha_owner,2);place(middle,3);place(upper,4);
      enabled(upper,false);select(*board.output_camera);require_action(editor.properties.set_properties({{"camera.distortion_k1",0.}}),"Set regional pinhole reference");
      const auto flat_pinhole=capture("participant-regions-flat-pinhole.png");select(*board.output_camera);
      require_action(editor.properties.set_properties({{"camera.distortion_k1",.35}}),"Distort progressive depth regions");
      const auto flat_lens=capture("participant-regions-flat-lens.png");require(differences(flat_pinhole,flat_lens)<20,"Lens warped flat regional paint");
      place(caster,5);enabled(caster,true);opacity(1);const auto footprint=capture("participant-regions-opaque-footprint.png");enabled(caster,false);
      enabled(alpha_owner,true);enabled(upper,true);
      require(editor.frame.scene().layers_3d && std::ranges::any_of(editor.frame.scene().layers_3d->layers,[](const auto& scope){return scope.regions.size()>=2;}),"Translucent flat separator did not form multiple depth regions");
      const auto began=std::chrono::steady_clock::now();const auto combined=capture("participant-regions-lens.png");
      std::printf("Filament progressive regions samples=%u elapsed_ms=%.3f\n",samples,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count());
      const auto regional_oracle=[&](const QImage& actual,const char* label){
        std::array<double,3> errors{};std::size_t count{};QRect mesh_bounds;
        const auto red=[](QColor c){return c.red()>250 && c.green()<5 && c.blue()<5;};
        for(int py=4;py<base.height()-4;++py)for(int px=4;px<base.width()-4;++px){
          if(!red(footprint.pixelColor(px,py)))continue;mesh_bounds=mesh_bounds.united(QRect(px,py,1,1));
          if(!red(footprint.pixelColor(px-3,py)) || !red(footprint.pixelColor(px+3,py)) || !red(footprint.pixelColor(px,py-3)) || !red(footprint.pixelColor(px,py+3)))continue;
          const auto bg=base.pixelColor(px,py),a=actual.pixelColor(px,py);const std::array b{linear(bg.red()),linear(bg.green()),linear(bg.blue())},value{linear(a.red()),linear(a.green()),linear(a.blue())};
          constexpr double q=.225;const std::array r{1.,0.,0.},cyan{0.,1.,1.};++count;
          for(unsigned c=0;c<3;++c){const double rear=q*r[c]+(1-q)*b[c];const double expected=q*r[c]+(1-q)*(.5*cyan[c]+.5*rear);errors[c]+=value[c]-expected;}
        }
        std::printf("Filament regional lens %s pixels=%zu mean_error=%g,%g,%g\n",label,count,errors[0]/std::max(std::size_t{1},count),errors[1]/std::max(std::size_t{1},count),errors[2]/std::max(std::size_t{1},count));
        require(count>100 && std::abs(errors[0]/count)<.01 && std::abs(errors[1]/count)<.01 && std::abs(errors[2]/count)<.01,"Regional lens mean differs from analytic composition");
        std::size_t flat_count{},flat_changed{};mesh_bounds.adjust(-12,-12,12,12);
        for(int py=0;py<base.height();++py)for(int px=0;px<base.width();++px)if(!mesh_bounds.contains(px,py)){
          const auto a=actual.pixelColor(px,py),b=flat_lens.pixelColor(px,py);++flat_count;flat_changed+=std::abs(a.red()-b.red())+std::abs(a.green()-b.green())+std::abs(a.blue()-b.blue())>6;
        }
        require(flat_count>100 && flat_changed<20,"Progressive lens composition changed flat-only paint");
      };
      regional_oracle(combined,"filament");toggle();regional_oracle(capture("participant-regions-native.png"),"native");toggle();
    }

  }
  toggle();toggle();require(editor.session.open(original_file).ok,"Restore participant fixture document");window.sync_panels({});
  capture_source("participant-original-restored.png");
}
}
