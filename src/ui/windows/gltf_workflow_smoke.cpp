#include "gltf_workflow_smoke.hpp"
#include "gltf_card_workflow.hpp"
#include "gltf_particle_workflow.hpp"
#include "gltf_alpha_workflow.hpp"
#include "gltf_catcher_workflow.hpp"
#include "gltf_lens_workflow.hpp"
#include "gltf_performance_workflow.hpp"
#include "gltf_participant_workflow.hpp"
#include "desktop_window.hpp"
#include "image_controls.hpp"
#include "hierarchy_tree.hpp"
#include "image_link_job.hpp"
#include <fstream>
#include <algorithm>
#ifdef VECTO_GLTF_CANVAS
#include "renderer/gltf/canvas_service.hpp"
#include "renderer/gltf/layer_session.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/core/solid_scene.hpp"
#include <limits>
#include <cmath>
#endif
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtGui/QImage>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QToolTip>
#include <QtGui/QHelpEvent>
#include <QtGui/QCursor>
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/camera_commands.hpp"
#include <stdexcept>
namespace vecto_desktop {
namespace {
using namespace vecto::core;
using namespace vecto::ui::windows;
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
std::string color_artwork(const Document& document) {
  // Recent-color metadata intentionally survives undo; all authored artwork must restore.
  auto copy=document;copy.swatches.set_recent_colors({});return DocumentCodec::encode(copy);
}
void record_metrics(VectoWindow& window,const char* operation) {
  const auto& evaluation=window.editor().frame.metrics();const auto& render=window.canvas().metrics();
  std::printf("Desktop metrics operation=%s evaluations=%llu evaluation_ms=%.6f frames=%llu renderer_ms=%.6f overlay_ms=%.6f\n",
    operation,static_cast<unsigned long long>(evaluation.updates),evaluation.last_duration_ms,
    static_cast<unsigned long long>(render.frames_presented),render.last_renderer_duration_ms,render.last_overlay_duration_ms);
}
void settle(int ms=30) {QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
template<class Predicate> void until(Predicate predicate,const char* operation="Desktop glTF workflow") {
  QElapsedTimer timer;timer.start();while(!predicate()) {
    if(timer.elapsed()>=60000)throw std::runtime_error(std::string(operation)+" timed out");
    settle();
  }
}

void key(QWidget& widget,int code,Qt::KeyboardModifiers modifiers={},QString text={}) {
  QKeyEvent press(QEvent::KeyPress,code,modifiers,text),release(QEvent::KeyRelease,code,modifiers,text);
  QApplication::sendEvent(&widget,&press);QApplication::sendEvent(&widget,&release);
}
void filename(const QString& path) {
  QTimer::singleShot(150,[path] {
    auto* dialog=QApplication::activeModalWidget();
    auto* field=dialog?dialog->findChild<QLineEdit*>("FileBrowserName"):nullptr;
    if(!field) {std::fprintf(stderr,"Missing production file browser\n");QApplication::exit(1);return;}
    field->setFocus();key(*field,Qt::Key_A,Qt::ControlModifier);key(*field,0,{},path);key(*field,Qt::Key_Return);
  });
}
template<class Control> Control* gltf_control(VectoWindow& window,const char* name) {
  // Nested test loops retain deleteLater rows; select the current inspector row.
  for(auto* field:window.findChildren<Control*>(name)) {
    for(auto* parent=static_cast<QWidget*>(field);parent;parent=parent->parentWidget()) {
      if(parent->isHidden())break;
      if(parent->objectName()=="GltfControls")return field;
    }
  }
  return nullptr;
}
void expose(QWidget& field) {
  for(auto* parent=field.parentWidget();parent;parent=parent->parentWidget()) {
    if(auto* tabs=qobject_cast<QTabWidget*>(parent))
      for(int i=0;i<tabs->count();++i)if(tabs->widget(i)->isAncestorOf(&field))tabs->setCurrentIndex(i);
    if(auto* scroll=qobject_cast<QScrollArea*>(parent))scroll->ensureWidgetVisible(&field);
  }
  settle();require(field.isVisible(),qPrintable("glTF production control not visible: "+field.objectName()));
}
void pointer(QWidget& widget,QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons held) {
  QMouseEvent event(type,point,widget.mapToGlobal(point.toPoint()),button,held,Qt::NoModifier);
  QApplication::sendEvent(&widget,&event);settle();
}
}
void run_gltf_workflow_smoke(VectoWindow& window,const QString& directory,const QString& source) {
  try {
    QDir().mkpath(directory);const QDir output(directory);auto& editor=window.editor();
    require(editor.session.new_document().ok,"Create workflow document");
    window.sync_panels({});
    window.resize(1600,1000);window.show();window.raise();window.activateWindow();settle(300);
    auto* place=window.findChild<QAction*>("Place");require(place,"Missing Place command");
    filename(source);place->trigger();
    until([&]{const auto& images=editor.session.document().raster.images();return images.size()==1 && images.front().gltf_source;});
    const auto owner=editor.session.document().raster.images().front().id;
    require(editor.session.document().raster.images().front().gltf.has_value(),"Place did not create linked glTF intent");
    // The production link preparation rejects cancellation, disappearance and
    // unaccepted replacement while leaving accepted intent immutable.
    const auto accepted=*editor.session.document().raster.find_image(owner);
    const auto layer=enclosing_layer_3d(editor.session.document(),owner);
    require(layer && editor.session.document().layers_3d.all().size()==1 && accepted.transform.spatial.enabled,
        "Ordinary Place did not create a spatial GLTF in a native 3D Layer");
    const auto initial_camera=editor.session.document().artboard().output_camera;
    require(initial_camera.has_value(),"First imported scene has no authored output camera");
    require(editor.session.undo_size()==1,"Placement, hierarchy, layer and camera must be one undo step");
    auto rejected=[&](ImageIntent request,std::stop_token stop={}) {
      try {(void)ImageLinkJob::prepare(std::move(request),false,stop);return false;}
      catch(const std::exception&) {return true;}
    };
    std::stop_source cancelled;cancelled.request_stop();require(rejected(accepted,cancelled.get_token()),"Cancelled glTF source was accepted");
    auto missing=accepted;missing.locator=output.filePath("missing.glb").toStdString();require(rejected(missing),"Missing glTF source was accepted");
    const auto replacement=output.filePath("replacement.glb");require(QFile::copy(source,replacement),"Copy replacement fixture");
    QFile changed(replacement);require(changed.open(QIODevice::ReadWrite),"Open replacement fixture");
    auto bytes=changed.readAll();const auto name=bytes.indexOf("\"name\":\"");require(name>=0,"Fixture needs a named object");
    bytes[name+8]=bytes[name+8]=='X'?'Y':'X';require(changed.seek(0) && changed.write(bytes)==bytes.size(),"Write changed source name");changed.close();
    auto relink=accepted;relink.locator=replacement.toStdString();require(rejected(relink),"Changed source accepted without Update");
    {const auto updated=ImageLinkJob::prepare(relink,true,{});require(updated.intent.digest!=accepted.digest && updated.intent.gltf==accepted.gltf,"Update did not preserve authored reference settings");
      const auto before=DocumentCodec::encode(editor.session.document());
      require(!editor.images.replace_images({updated.intent}).ok && DocumentCodec::encode(editor.session.document())==before,"Ambiguous source revision did not reject atomically");}
    require(QFile::remove(replacement) && QFile::copy(source,replacement),"Restore unchanged source for safe relink");
    window.sync_panels({});window.canvas().submit_scene();settle(2000);
    const auto capture_source=[&](const QString& name) {
      bool submitted{};
      try {until([&] {
        if(!std::ranges::all_of(editor.session.document().raster.images(),[](const auto& image){return !image.gltf || bool(image.gltf_source);}))return false;
        // Submit the source-complete snapshot, then await that layer publication
        // within the same deadline; an older ready body may omit linked meshes.
        if(!submitted){window.canvas().submit_scene();submitted=true;}
        return window.canvas().native_layers_ready();
      },qPrintable("Native layer and source capture readiness: "+name));}
      catch (const std::exception& error) {throw std::runtime_error(std::string(error.what())+"; "+window.canvas().native_layers_readiness());}
      window.canvas().enable_diagnostic_capture(true);window.canvas().submit_scene();
      const auto capture=window.canvas().consume_diagnostic_frame();window.canvas().enable_diagnostic_capture(false);
      require(capture.has_value(),"GLTF source visibility diagnostic capture unavailable");
      QImage pixels(capture->bgra_pixels.data(),int(capture->width),int(capture->height),int(capture->width*4),QImage::Format_ARGB32_Premultiplied);
      require(pixels.save(output.filePath(name)),"GLTF source visibility capture could not be saved");
    };
    capture_source("source-visible-before.png");
    // Reuse the retained stroke in ordinary workflow and focused Filament tracing.
    const auto paint_stroke=[&] {
      const bool paint_trace=qEnvironmentVariableIsSet("VECTO_FILAMENT_PAINT_TRACE");
      const auto paint_toggle=[&]{const QPointF point(window.canvas().width()-24.,288.);pointer(window.canvas(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);pointer(window.canvas(),QEvent::MouseButtonRelease,point,Qt::LeftButton,Qt::NoButton);window.sync_panels({});window.canvas().submit_scene();until([&]{return window.canvas().native_layers_ready();});};
      const bool restore_native=paint_trace && window.canvas().native_layers_readiness().find("Filament")==std::string::npos;
      if(paint_trace){if(restore_native)paint_toggle();require(window.canvas().native_layers_readiness().find("Filament")!=std::string::npos,"Paint trace requires Filament");require(editor.session.clear_selection().ok,"Clear traced paint selection");window.sync_panels({});window.canvas().submit_scene();until([&]{return window.canvas().native_layers_ready();});}
      window.canvas().activate_paint_field_tool(true);window.canvas().setFocus();
      if(paint_trace){window.canvas().submit_scene();until([&]{return window.canvas().native_layers_ready();});}
      const auto paint_lifetime=vecto::renderer::gltf::layer_lifetime_stats();if(paint_trace)std::fprintf(stderr,"Filament retained paint begin\n");
      const auto before_paint=editor.session.undo_size();const QPointF start(window.canvas().rect().center());
      pointer(window.canvas(),QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
      for(int i=1;i<=12;++i)pointer(window.canvas(),QEvent::MouseMove,start+QPointF(i*5,-i*2),Qt::NoButton,Qt::LeftButton);
      pointer(window.canvas(),QEvent::MouseButtonRelease,start+QPointF(60,-24),Qt::LeftButton,Qt::NoButton);
      until([&]{return !editor.session.transaction_active();});
      require(!editor.session.document().raster.paint_layers().empty() && editor.session.undo_size()==before_paint+1,"Real paint stroke did not commit");
      if(paint_trace){window.canvas().submit_scene();until([&]{return window.canvas().native_layers_ready();});const auto after=vecto::renderer::gltf::layer_lifetime_stats();std::fprintf(stderr,"Filament retained paint end renders=%llu materials=%llu rebinds=%llu\n",static_cast<unsigned long long>(after.rendered_frames-paint_lifetime.rendered_frames),static_cast<unsigned long long>(after.material_uploads-paint_lifetime.material_uploads),static_cast<unsigned long long>(after.target_rebinds-paint_lifetime.target_rebinds));}
      record_metrics(window,"paint-commit");
      const auto painted=DocumentCodec::encode(editor.session.document());
      require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())!=painted,"Undo paint over glTF");
      require(editor.session.redo().ok && DocumentCodec::encode(editor.session.document())==painted,"Redo paint over glTF");
      if(restore_native){paint_toggle();require(window.canvas().native_layers_readiness().find("enabled=1")!=std::string::npos,"Restore native renderer after paint trace");}
      window.canvas().activate_move_tool(false);
    };
    if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_QUALIFY")) {
      require(window.canvas().native_layers_readiness().find("Filament")!=std::string::npos,"Default native layer does not use Filament");
#ifdef VECTO_GLTF_CANVAS
      const auto lifetime_before=vecto::renderer::gltf::layer_lifetime_stats();
      const auto initial_size=window.size();qint64 maximum_update_ms{};
      for(int frame=1;frame<=12;++frame) {
        QElapsedTimer update;update.start();
        require(editor.timeline.set_current_frame(frame).ok,"Filament lifetime animated seek");
        window.resize(initial_size.width()-frame*3,initial_size.height()-frame*2);
        window.sync_panels({});window.canvas().submit_scene();QApplication::processEvents();
        if(frame%3==0) {
          until([&]{return window.canvas().native_layers_ready();},"Filament coalesced resize readiness");
          maximum_update_ms=std::max(maximum_update_ms,update.elapsed());
        }
      }
      // Small crop changes reuse the padded target; a large enlargement must rebind.
      window.resize(initial_size*3/2);window.sync_panels({});window.canvas().submit_scene();
      until([&]{return window.canvas().native_layers_ready();},"Filament enlarged extent readiness");
      window.resize(initial_size);window.sync_panels({});window.canvas().submit_scene();
      until([&]{return window.canvas().native_layers_ready();},"Filament restored extent readiness");
      const auto lifetime_after=vecto::renderer::gltf::layer_lifetime_stats();
      require(lifetime_after.engines==lifetime_before.engines,"Filament rebuilt engine during sampled crop/view changes");
      require(lifetime_after.material_uploads==lifetime_before.material_uploads,"Filament reuploaded unchanged material textures during animation");
      require(lifetime_after.target_rebinds>lifetime_before.target_rebinds,"Filament lifetime regression did not exercise target resize");
      std::printf("Filament lifetime regression engines=%llu material_uploads=%llu target_rebinds=%llu maximum_update_ms=%lld\n",
        static_cast<unsigned long long>(lifetime_after.engines-lifetime_before.engines),
        static_cast<unsigned long long>(lifetime_after.material_uploads-lifetime_before.material_uploads),
        static_cast<unsigned long long>(lifetime_after.target_rebinds-lifetime_before.target_rebinds),static_cast<long long>(maximum_update_ms));
#endif
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_PLAYBACK_QUALIFY")) {
        require(editor.session.clear_selection().ok && editor.timeline.set_current_frame(0).ok,"Prepare mesh-only playback capture");
        window.sync_panels({});capture_source("filament-playback-before.png");
        QImage previous(output.filePath("filament-playback-before.png"));unsigned mesh_updates{};
        require(editor.timeline.set_playing(true).ok,"Start Filament transport playback");window.sync_panels({});
        for(unsigned sample=0;sample<12;++sample) {
          settle(80);
          require(editor.timeline.playing(),"Playback ended before mesh progress could be observed");
          // Capture while transport keeps running: waiting for native_layers_ready
          // or stopping first would hide continuous-request starvation. Selection
          // is empty so animated bounds cannot satisfy this mesh pixel check.
          window.canvas().enable_diagnostic_capture(true);window.canvas().submit_scene();
          const auto frame=window.canvas().consume_diagnostic_frame();window.canvas().enable_diagnostic_capture(false);
          require(frame.has_value(),"Filament playback capture unavailable");
          const QImage pixels(frame->bgra_pixels.data(),int(frame->width),int(frame->height),int(frame->width*4),QImage::Format_ARGB32_Premultiplied);
          require(pixels.size()==previous.size(),"Playback capture size changed");std::size_t changed{};
          for(int y=pixels.height()/4;y<pixels.height()*3/4;++y)for(int x=pixels.width()/4;x<pixels.width()*3/4;++x) {
            const auto a=pixels.pixelColor(x,y),b=previous.pixelColor(x,y);
            if(std::abs(a.red()-b.red())+std::abs(a.green()-b.green())+std::abs(a.blue()-b.blue())>30)++changed;
          }
          if(changed>100)++mesh_updates;
          require(pixels.save(output.filePath(QString("filament-playing-%1.png").arg(sample))),"Save ongoing playback capture");
          previous=pixels.copy();
        }
        require(editor.timeline.set_playing(false).ok,"Stop Filament transport playback");window.sync_panels({});
        require(mesh_updates>=2,"Timeline advanced without publishing animated mesh pixels during playback");
        capture_source("filament-playback-settled.png");
      }
      require(editor.timeline.set_current_frame(12).ok,"Filament animated seek");window.sync_panels({});capture_source("filament-frame-12.png");
      require(window.canvas().metrics().interactive_readbacks==0,"Filament introduced interactive readbacks");
      const auto before=DocumentCodec::encode(editor.session.document());
      const QPointF control(window.canvas().width()-24.,window.canvas().height()<270?168.:288.);
      QCursor::setPos(window.canvas().mapToGlobal(control.toPoint()));settle();pointer(window.canvas(),QEvent::MouseMove,control,Qt::NoButton,Qt::NoButton);
      // The owner removed the Path Tracer button tooltip; hovering it must not show one.
      require(window.canvas().toolTip().isEmpty(),"Path Tracer button must not show a tooltip");
      const auto toggle=[&]{pointer(window.canvas(),QEvent::MouseButtonPress,control,Qt::LeftButton,Qt::LeftButton);pointer(window.canvas(),QEvent::MouseButtonRelease,control,Qt::LeftButton,Qt::NoButton);};
      toggle();capture_source("path-traced-frame-12.png");require(window.canvas().native_layers_readiness().find("enabled=1")!=std::string::npos,"Toggle did not enable native path tracer");
      toggle();capture_source("filament-restored-frame-12.png");require(window.canvas().native_layers_readiness().find("Filament")!=std::string::npos,"Toggle did not restore Filament");
      require(DocumentCodec::encode(editor.session.document())==before,"Renderer switch changed document state");
      require(editor.timeline.set_current_frame(13).ok,"Filament seek before immediate hide");window.sync_panels({});window.canvas().submit_scene();
      require(editor.session.set_selection(owner).ok && editor.properties.set_properties({{"node.enabled",false}}).ok,"Hide imported root");window.sync_panels({});capture_source("filament-hidden.png");
      const QImage visible_pixels(output.filePath("filament-restored-frame-12.png")),hidden_pixels(output.filePath("filament-hidden.png"));
      std::size_t changed_pixels{};
      for(int y=visible_pixels.height()/3;y<visible_pixels.height()*2/3;++y)for(int x=visible_pixels.width()/3;x<visible_pixels.width()*2/3;++x) {
        const auto a=visible_pixels.pixelColor(x,y),b=hidden_pixels.pixelColor(x,y);
        if(std::abs(a.red()-b.red())+std::abs(a.green()-b.green())+std::abs(a.blue()-b.blue())>30)++changed_pixels;
      }
      require(changed_pixels>5000,"Filament model interior is empty despite ready presentation (camera culling regression)");
      require(editor.timeline.set_current_frame(12).ok,"Restore Filament sampled frame");
      require(editor.properties.set_properties({{"node.enabled",true}}).ok,"Restore imported root");window.sync_panels({});capture_source("filament-restored.png");
      require(editor.session.save(output.filePath("filament-native-clean.vecto").toStdString()).ok,"Save Filament native scene");
#ifdef VECTO_GLTF_CANVAS
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_PERFORMANCE_QUALIFY")) {
        qualify_filament_performance(window,output,owner);
        std::puts(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_PERFORMANCE_DIAGNOSTIC")?"Diagnostic complete: Filament shared-scene timing":"Success: Filament shared-scene performance");QApplication::exit(0);return;
      }
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_LENS_QUALIFY"))
        qualify_filament_lens(window,output,*layer,owner,capture_source,toggle);
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_ALPHA_QUALIFY"))
        qualify_filament_alpha(window,output,*layer,owner,capture_source,toggle);
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_PARTICLES_QUALIFY"))
        qualify_filament_particles(window,output,*layer,capture_source,toggle);
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CATCHER_QUALIFY"))
        qualify_filament_catcher(window,output,*layer,owner,capture_source,toggle);
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_PARTICIPANT_QUALIFY"))
        qualify_filament_participant(window,output,*layer,owner,capture_source,toggle);
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_CARDS_QUALIFY")) {
        qualify_filament_cards(window,output,*layer,capture_source,toggle);
      }
      if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_REGIONS_QUALIFY")) {
        // Start from the same saved mesh-only scene even when the card lane ran.
        require(editor.session.open(output.filePath("filament-native-clean.vecto").toStdString()).ok,"Restore native scene for paint regions");
        require(editor.timeline.set_current_frame(12).ok,"Set region proof frame");
        const auto board=editor.session.document().artboard();
        // Place creates a spatial Layer parent. A child's disabled spatial flag
        // does not cancel inherited 3D, so explicitly make this parent planar.
        // Its XY translation stays intact and the imported mesh retains its own 3D flag.
        require(editor.session.set_selection(*layer).ok && editor.properties.set_properties({{std::string(kSpatialEnabled),false}}).ok,
          "Make layer parent planar for mixed flat/3D composition");
        require(editor.session.document().object_of(owner)->transform.spatial.enabled,"Imported mesh lost its spatial intent");
        require(editor.session.clear_selection().ok,"Clear planar layer selection");window.sync_panels({});capture_source("filament-regions-baseline.png");
        const auto parent_world=editor.session.document().world_transform(*layer);
        const auto parent_inverse=parent_world?inverse(affine_from(*parent_world)):std::nullopt;
        require(parent_inverse.has_value(),"Flat artwork requires invertible layer placement");
        const auto local_bounds=transformed_bounds(Rect{0,0,board.width,board.height},*parent_inverse);
        const auto place_at=[&](Uuid id,std::size_t index) {
          require(editor.hierarchy.move_hierarchy({id},{board.id,*layer,index}).ok,"Reorder region participant");
        };
        require(editor.session.set_selection(*layer).ok && editor.creation.create_rectangle(CreationMode::child).ok,"Create flat artwork in native layer");
        const auto flat=*editor.session.selection().primary;
        require(editor.properties.set_properties({{std::string(kSpatialEnabled),false},
          {std::string(kPrimitiveWidth),local_bounds.width},{std::string(kPrimitiveHeight),local_bounds.height},
          {"transform.position.x",local_bounds.x+local_bounds.width*.5},{"transform.position.y",local_bounds.y+local_bounds.height*.5},
          {"transform.scale.x",1.},{"transform.scale.y",1.},
          {std::string(kBaseFillColor),Color{255,0,255,255}}}).ok,"Cover native layer with flat magenta artwork");
        SolidSourceCache flat_sources;
        const auto flat_gathers=vecto::solid::gather_layers_3d(editor.frame.scene(),editor.session.displayed_document(),{},&flat_sources);
        require(std::ranges::any_of(flat_gathers,[](const auto& entry){return !entry.second.objects.empty() && entry.second.cards.empty();}),"Reopened GLTF must remain mesh transport, not a raster placeholder");
        require(std::ranges::any_of(flat_gathers,[&](const auto& entry) {
          return std::ranges::any_of(entry.second.artwork_items,[&](std::size_t index) {
            const auto& item=editor.frame.scene().items[index];
            return item.owner==flat && !item.spatial_card && item.visual_bounds.width>=board.width*.99 && item.visual_bounds.height>=board.height*.99;
          });
        }),"Region fixture is not full-size flat artwork in the evaluated paint program");
        const auto capture=[&](const char* name) {require(editor.session.clear_selection().ok,"Clear regional proof selection");window.sync_panels({});capture_source(name);return QImage(output.filePath(name));};
        const auto magenta=[](QColor c){return c.red()>150 && c.blue()>150 && c.green()<100;};
        const auto changed_magenta=[&](const QImage& a,const QImage& b) {
          require(a.size()==b.size(),"Region captures have different dimensions");std::size_t count{};
          for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x)
            if(magenta(a.pixelColor(x,y)) && !magenta(b.pixelColor(x,y)))++count;
          return count;
        };
        // Painter order is back-to-front: index zero is the back of a parent.
        place_at(flat,2);const auto front=capture("filament-flat-front.png");
        place_at(flat,0);const auto behind=capture("filament-flat-behind.png");
        const auto hidden=changed_magenta(front,behind);
        require(hidden>500,"Flat artwork did not move from in front of to behind the mesh");
        require(editor.hierarchy.duplicate_hierarchy({owner},{board.id,*layer,0}).ok,"Duplicate mesh for second paint/depth region");
        const auto upper=*editor.session.selection().primary;
        require(upper!=owner && upper!=flat,"Duplicate region mesh identity missing");
        place_at(upper,0);place_at(flat,0);place_at(owner,0);
        const auto middle=capture("filament-flat-between.png");
        require(editor.frame.scene().layers_3d && std::ranges::any_of(editor.frame.scene().layers_3d->layers,
          [](const auto& scope){return scope.regions.size()>=2;}),"Flat artwork did not split two depth regions");
        require(changed_magenta(front,middle)>500,"Front regional mesh did not occlude the middle artwork");
        require(editor.hierarchy.set_node_enabled(upper,false).ok,"Hide front regional mesh");
        const auto exposed=capture("filament-flat-exposed.png");
        require(changed_magenta(exposed,middle)>500,"Rear region leaked depth across the flat artwork");
        require(editor.session.set_selection(flat).ok && editor.properties.set_properties({{std::string(kBaseFillColor),Color{255,0,255,128}}}).ok,
          "Make flat artwork translucent over the rear region");
        const auto translucent_mesh=capture("filament-flat-translucent-mesh.png");
        require(editor.hierarchy.set_node_enabled(owner,false).ok,"Hide rear regional mesh for artwork-only body");
        const auto translucent_only=capture("filament-flat-translucent-only.png");
        std::size_t through_alpha{};
        for(int y=0;y<front.height();++y)for(int x=0;x<front.width();++x) {
          const auto a=translucent_mesh.pixelColor(x,y),b=translucent_only.pixelColor(x,y);
          if(magenta(front.pixelColor(x,y)) && !magenta(behind.pixelColor(x,y)) &&
              std::abs(a.red()-b.red())+std::abs(a.green()-b.green())+std::abs(a.blue()-b.blue())>30)++through_alpha;
        }
        require(through_alpha>500,"Translucent flat artwork did not show the rear mesh through its alpha");
        require(editor.session.set_selection(flat).ok && editor.properties.set_properties({{std::string(kBaseFillColor),Color{255,0,255,255}}}).ok,
          "Restore opaque flat artwork");
        const auto flat_only=capture("filament-flat-only.png");
        require(changed_magenta(flat_only,middle)>500,"Artwork-only body did not preserve flat artwork");
        require(editor.hierarchy.set_node_enabled(owner,true).ok && editor.hierarchy.set_node_enabled(upper,true).ok,"Restore both regional meshes");
        capture("filament-regions-restored.png");
        const auto uploads=vecto::renderer::gltf::layer_lifetime_stats();
        require(editor.session.set_selection(flat).ok && editor.timeline.add_or_update_key(std::string(kBaseFillColor)).ok,"Key flat artwork colour");
        require(editor.timeline.set_current_frame(24).ok && editor.properties.set_properties({{std::string(kBaseFillColor),Color{0,255,255,255}}}).ok &&
          editor.timeline.add_or_update_key(std::string(kBaseFillColor)).ok,"Key sampled flat artwork colour edit");
        const auto cyan=capture("filament-regions-keyed-cyan.png");
        require(changed_magenta(middle,cyan)>500,"Sampled artwork colour did not update the complete region body");
        require(editor.timeline.set_current_frame(12).ok,"Seek first flat artwork key");
        const auto restored=capture("filament-regions-keyed-magenta.png");
        require(changed_magenta(restored,cyan)>500,"Sampled flat artwork key did not restore magenta pixels");
        const auto reused=vecto::renderer::gltf::layer_lifetime_stats();
        require(reused.engines==uploads.engines && reused.material_uploads==uploads.material_uploads,
          "Flat artwork sampling rebuilt Filament engines or unchanged material uploads");
        if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_REGION_CARDS_QUALIFY")) {
          const auto regional_card_base=output.filePath("filament-before-region-cards.vecto").toStdString();require(editor.session.save(regional_card_base).ok,"Save regional fixture before cards");
          std::vector<Uuid> cards;
          for(const auto index:{std::size_t(0),std::size_t(4)}) {
            require(editor.hierarchy.duplicate_hierarchy({flat},{board.id,*layer,index}).ok,"Duplicate artwork into separate depth regions");
            cards.push_back(*editor.session.selection().primary);
            require(editor.properties.set_properties({{std::string(kSpatialEnabled),true},{std::string(kPrimitiveWidth),local_bounds.width*4},{std::string(kPrimitiveHeight),local_bounds.height*4},{"transform.position.z",-local_bounds.width*2},{std::string(kBaseFillColor),Color{0,0,255,255}}}).ok,"Place regional artwork in front of its mesh");
          }
          SolidSourceCache card_sources;const auto card_gathers=vecto::solid::gather_layers_3d(editor.frame.scene(),editor.session.displayed_document(),{},&card_sources);
          require(std::ranges::any_of(card_gathers,[](const auto& entry){return entry.second.cards.size()==2;}),"Regional card fixture must contain two cards");
          const auto both=capture("filament-region-cards.png");
          for(const auto card:cards)require(editor.hierarchy.set_node_enabled(card,false).ok,"Hide regional card");
          const auto hidden_cards=capture("filament-region-cards-hidden.png");std::size_t changed{};
          for(int y=0;y<both.height();++y)for(int x=0;x<both.width();++x)if(both.pixelColor(x,y)!=hidden_cards.pixelColor(x,y))++changed;
          require(changed>500,"Separate regional cards did not affect composed pixels");
          for(const auto card:cards)require(editor.hierarchy.set_node_enabled(card,true).ok,"Restore regional card");
          const auto cards_file=output.filePath("filament-region-cards-clean.vecto").toStdString();
          require(editor.session.save(cards_file).ok && editor.session.open(cards_file).ok && editor.timeline.set_current_frame(12).ok,"Save/reopen regional cards");capture("filament-region-cards-reopened.png");
          require(editor.session.open(regional_card_base).ok && editor.timeline.set_current_frame(12).ok,"Restore original regional fixture");capture("filament-regions-after-cards.png");
        }
        const auto region_document=DocumentCodec::encode(editor.session.document());
        toggle();capture("path-traced-regions.png");toggle();
        const auto switched=capture("filament-regions-switched-back.png");
        require(DocumentCodec::encode(editor.session.document())==region_document,"Region renderer switch changed authored state");
        require(changed_magenta(switched,cyan)>500,"Filament region composition did not return after renderer switching");
        const auto inspection=output.filePath("filament-regions-clean.vecto").toStdString();
        require(editor.session.save(inspection).ok && editor.session.open(inspection).ok,"Save/reopen regional composition");
        capture("filament-regions-reopened.png");
        require(window.canvas().metrics().interactive_readbacks==0,"Region composition introduced interactive readbacks");
        std::printf("Filament paint regions front_to_back_pixels=%zu alpha_revealed_pixels=%zu, sampled colour and retained material checks passed\n",hidden,through_alpha);
        if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_SCOPES_QUALIFY")) {
          // Opening a document resets playback to its start; compare the same sampled pose.
          require(editor.timeline.set_current_frame(12).ok,"Set isolated scope proof frame");
          require(editor.session.set_selection(std::vector<Uuid>{flat,upper},upper).ok && editor.creation.create_group().ok,
            "Wrap front artwork and mesh in an ordinary group");
          const auto group=*editor.session.selection().primary;
          const auto edit_scope=[&](double opacity,const char* blend) {
            require(editor.session.set_selection(group).ok && editor.properties.set_properties({
              {std::string(kNodeOpacity),opacity},{std::string(kNodeBlendMode),std::string(blend)}}).ok,"Edit isolated scope appearance");
          };
          const auto difference=[](const QImage& a,const QImage& b) {
            require(a.size()==b.size(),"Scope captures have different dimensions");std::size_t count{};
            for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x) {
              const auto p=a.pixelColor(x,y),q=b.pixelColor(x,y);
              if(std::abs(p.red()-q.red())+std::abs(p.green()-q.green())+std::abs(p.blue()-q.blue())>30)++count;
            }
            return count;
          };
          edit_scope(1.,"normal");const auto opaque=capture("filament-scope-opaque.png");
          require(editor.frame.scene().layers_3d && std::ranges::any_of(editor.frame.scene().layers_3d->layers,[&](const auto& scope) {
            return std::ranges::any_of(scope.body_program,[&](const auto& command) {
              return command.operation==Layer3DPaintOperation::enter_scope &&
                editor.frame.scene().paint_scopes.at(command.index).blend_mode==BlendMode::normal;
            });
          }),"Fixture did not publish an ordinary isolated body scope");
          edit_scope(.5,"normal");const auto half=capture("filament-scope-half.png");
          require(difference(opaque,half)>500,"Isolated scope opacity did not affect its completed body");
          require(editor.hierarchy.set_node_enabled(group,false).ok,"Hide isolated group");
          const auto backdrop=capture("filament-scope-hidden.png");
          require(difference(half,backdrop)>500,"Half-opacity scope disappeared instead of blending");
          require(editor.hierarchy.set_node_enabled(group,true).ok,"Restore isolated group");
          edit_scope(.5,"multiply");const auto multiply=capture("filament-scope-multiply.png");
          require(difference(half,multiply)>500,"Isolated scope blend did not affect the body backdrop");
          edit_scope(.5,"normal");
          require(editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,"Key isolated group opacity");
          require(editor.timeline.set_current_frame(24).ok,"Seek second scope key");
          edit_scope(1.,"normal");
          require(editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,"Key opaque isolated group");
          capture("filament-scope-keyed-opaque.png");
          require(editor.timeline.set_current_frame(12).ok,"Restore half-opacity group key");
          const auto keyed=capture("filament-scope-keyed-half.png");
          require(difference(keyed,half)<50,"Sampled scope opacity did not restore its composed pixels");
          if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_FILTERS_QUALIFY")) {
            const auto scope_path=output.filePath("filament-scopes-before-filter.vecto").toStdString();
            require(editor.session.save(scope_path).ok,"Save scope before filter qualification");
            require(editor.session.set_selection(group).ok && editor.creation.create_filter_layer().ok,
              "Wrap composed group in a filter layer");
            const auto filter=*editor.session.selection().primary;
            const auto unfiltered=capture("filament-filter-input.png");
            require(editor.effects.add_effect(filter,EffectType::invert_colors).ok,"Add filter to composed mesh and artwork");
            const auto effect=*editor.session.selected_effect();
            const auto inverted=capture("filament-filter-inverted.png");
            require(difference(unfiltered,inverted)>500,"Filter did not change the completed mesh/artwork body");
            require(editor.session.undo().ok,"Undo composed filter");
            require(difference(capture("filament-filter-undo.png"),unfiltered)<50,"Filter undo did not restore input");
            require(editor.session.redo().ok,"Redo composed filter");
            require(difference(capture("filament-filter-redo.png"),inverted)<50,"Filter redo did not restore result");
            const std::vector<AnimationPropertyAddress> addresses{
              {effect.definition,effect_animation_property(effect.effect,"invert_colors.amount")}};
            require(editor.timeline.component_animation_command(addresses,ComponentKeyCommand::set).ok,
              "Key composed filter amount");
            require(editor.timeline.set_current_frame(24).ok,"Seek second filter key");
            const auto second_inverted=capture("filament-filter-second-inverted.png");
            EffectProperties edit;edit.invert_colors=InvertColorsPatch{.amount=0.};
            require(editor.effects.set_effect_properties({effect},edit).ok &&
              editor.timeline.component_animation_command(addresses,ComponentKeyCommand::set).ok,"Key filter pass-through");
            const auto zero=capture("filament-filter-keyed-zero.png");
            require(difference(zero,second_inverted)>500,"Animated filter amount did not change the same sampled body");
            require(editor.timeline.set_current_frame(12).ok,"Restore inverted filter key");
            require(difference(capture("filament-filter-keyed.png"),inverted)<50,"Sampled filter did not restore composed pixels");
            require(editor.timeline.set_current_frame(24).ok,"Resample filter zero key");
            require(difference(capture("filament-filter-resampled-zero.png"),zero)<50,"Zero filter key did not restore pass-through pixels");
            require(editor.timeline.set_current_frame(12).ok,"Return to filter inspection frame");
            const auto filter_authored=DocumentCodec::encode(editor.session.document());
            toggle();capture("path-traced-filter.png");toggle();
            require(DocumentCodec::encode(editor.session.document())==filter_authored,"Filter renderer switch changed authored state");
            require(difference(capture("filament-filter-switched-back.png"),inverted)<50,"Filter pixels changed after switching");
            const auto filter_path=output.filePath("filament-filters-clean.vecto").toStdString();
            require(editor.session.save(filter_path).ok && editor.session.open(filter_path).ok &&
              editor.timeline.set_current_frame(12).ok,"Save/reopen filtered composition");
            require(difference(capture("filament-filter-reopened.png"),inverted)<50,"Filter pixels changed after save/reopen");
            require(window.canvas().metrics().interactive_readbacks==0,"Filtered scopes introduced interactive readbacks");
            require(editor.session.open(scope_path).ok && editor.timeline.set_current_frame(12).ok,"Restore ordinary scope qualification scene");
            std::printf("Filament filtered scopes pixels, undo/redo, animation, switching and persistence passed\n");
          }
          if(qEnvironmentVariableIsSet("VECTO_GLTF_FILAMENT_NESTED_QUALIFY")) {
            const auto capture_nested=[&](const char* name) {
              require(editor.session.set_selection(std::vector<Uuid>{},std::nullopt,false).ok,"Clear nested capture selection without history");
              window.sync_panels({});capture_source(name);return QImage(output.filePath(name));
            };
            const auto before_nested=output.filePath("filament-before-nested.vecto").toStdString();
            require(editor.session.save(before_nested).ok,"Save before nested qualification");
            require(editor.session.set_selection(group).ok && editor.creation.create_layer_3d().ok,"Wrap group in nested 3D Layer");
            const auto child=*editor.session.selection().primary;
            require(editor.properties.set_properties({{std::string(kSpatialEnabled),false}}).ok,"Keep nested artwork planar");
            const auto nested=capture_nested("filament-nested.png");
            require(editor.frame.scene().layers_3d && std::ranges::any_of(editor.frame.scene().layers_3d->layers,
              [](const auto& scope){return scope.parent_layer.has_value();}),"Fixture has no nested layer");
            require(editor.session.set_selection(child).ok && editor.properties.set_properties({{std::string(kNodeOpacity),.25}}).ok,
              "Edit nested layer opacity");
            const auto translucent=capture_nested("filament-nested-quarter.png");
            require(difference(nested,translucent)>500,"Nested layer opacity did not affect parent composition");
            require(editor.session.undo().ok,"Undo nested opacity");
            require(editor.session.document().object_of(child)->opacity==1.,"Undo did not restore authored nested opacity");
            require(difference(capture_nested("filament-nested-undo.png"),nested)<50,"Nested undo did not restore pixels");
            require(editor.session.redo().ok,"Redo nested opacity");
            require(difference(capture_nested("filament-nested-redo.png"),translucent)<50,"Nested redo did not restore pixels");
            require(editor.session.set_selection(child).ok && editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,
              "Key nested opacity");
            require(editor.timeline.set_current_frame(24).ok,"Seek nested second key");
            const auto second=capture_nested("filament-nested-second-quarter.png");
            require(editor.session.set_selection(child).ok && editor.properties.set_properties({{std::string(kNodeOpacity),1.}}).ok &&
              editor.timeline.add_or_update_key(std::string(kNodeOpacity)).ok,"Key nested opaque body");
            require(difference(capture_nested("filament-nested-second-opaque.png"),second)>500,"Nested animation edit did not update parent");
            require(editor.timeline.set_current_frame(12).ok,"Resample nested first key");
            require(difference(capture_nested("filament-nested-resampled.png"),translucent)<50,"Nested key did not restore parent pixels");
            const auto nested_path=output.filePath("filament-nested-clean.vecto").toStdString();
            require(editor.session.save(nested_path).ok && editor.session.open(nested_path).ok &&
              editor.timeline.set_current_frame(12).ok,"Save/reopen nested composition");
            require(difference(capture_nested("filament-nested-reopened.png"),translucent)<50,"Nested save/reopen changed pixels");
            require(window.canvas().metrics().interactive_readbacks==0,"Nested layers introduced interactive readbacks");
            require(editor.session.open(before_nested).ok && editor.timeline.set_current_frame(12).ok,"Restore ordinary scope fixture");
            std::printf("Filament nested layers pixels, undo/redo, animation and persistence passed\n");
          }
          const auto authored=DocumentCodec::encode(editor.session.document());
          toggle();capture("path-traced-scope.png");toggle();
          const auto switched_scope=capture("filament-scope-switched-back.png");
          require(DocumentCodec::encode(editor.session.document())==authored,"Scope renderer switch changed authored state");
          require(difference(switched_scope,half)<50,"Scope pixels changed after renderer switching");
          const auto scene_path=output.filePath("filament-scopes-clean.vecto").toStdString();
          require(editor.session.save(scene_path).ok && editor.session.open(scene_path).ok,"Save/reopen isolated scopes");
          require(editor.timeline.set_current_frame(12).ok,"Restore saved scope proof frame");
          const auto reopened=capture("filament-scope-reopened.png");
          require(difference(reopened,half)<50,"Isolated scope pixels changed after save/reopen");
          require(window.canvas().metrics().interactive_readbacks==0,"Isolated scopes introduced interactive readbacks");
          std::printf("Filament isolated scopes opacity, blend, animation, switching and persistence passed\n");

        }
      }
#endif
      if(qEnvironmentVariableIsSet("VECTO_FILAMENT_PAINT_TRACE"))paint_stroke();
      std::fprintf(stdout,"Success: Filament/native switching, animation, hide/restore, actual tooltip, no readbacks and saved scene.\n");QApplication::exit(0);return;
    }
    if(qEnvironmentVariableIsSet("VECTO_GLTF_NATIVE_QUALIFY")) {
      std::ofstream metrics(output.filePath("native-ui.tsv").toStdString());
      metrics<<"iteration\tframe\tevaluation_ms\trenderer_ms\toverlay_ms\tready_wait_ms\tinteractive_readbacks\teffect_surface_allocations\tretained_cache_bytes\tresize_commits\n";
      for(int i=0;i<70;++i) {
        const auto frame=(i*7)%91;
        QElapsedTimer elapsed;elapsed.start();
        std::fprintf(stderr,"native-qualification request=%d frame=%d\n",i,frame);
        require(editor.timeline.set_current_frame(frame).ok,"Qualification timeline seek");
        window.sync_panels({});window.canvas().submit_scene();
        until([&]{return window.canvas().native_layers_ready();},"Qualification native presentation");
        const auto& evaluation=editor.frame.metrics();const auto& rendering=window.canvas().metrics();
        metrics<<i<<'\t'<<frame<<'\t'<<evaluation.last_duration_ms<<'\t'<<rendering.last_renderer_duration_ms<<'\t'
               <<rendering.last_overlay_duration_ms<<'\t'<<elapsed.nsecsElapsed()/1.e6<<'\t'<<rendering.interactive_readbacks<<'\t'
               <<rendering.effect_surface_allocations<<'\t'<<rendering.retained_cache_bytes<<'\t'<<rendering.resize_commits<<'\n';metrics.flush();
        require(rendering.interactive_readbacks==0,"Native animation introduced interactive readbacks");
      }
      capture_source("animated-native.png");
      require(editor.timeline.set_current_frame(0).ok,"Reset before actual playback");
      window.sync_panels({});window.canvas().submit_scene();
      capture_source("playback-before.png");
      const auto before=window.canvas().metrics().frames_presented;
      require(editor.timeline.set_playing(true).ok,"Start ordinary playback");window.sync_panels({});
      settle(3000);
      require(editor.timeline.current_frame()!=0 && window.canvas().metrics().frames_presented>before,
          "Ordinary playback did not advance timeline and native canvas");
      require(editor.timeline.set_playing(false).ok,"Stop ordinary playback");window.sync_panels({});
      capture_source("playback-after.png");
      std::fprintf(stderr,"native-qualification requests-complete\n");
      if(!accepted.gltf_source->skins.empty()) {
        const auto joint=accepted.gltf_source->skins.front().joints.back();
        for(const auto& group:editor.session.document().groups())if(group.gltf_proxy && group.gltf_proxy->reference==owner && group.gltf_proxy->node==joint) {
          const auto id=group.id;
          require(editor.session.set_selection(id).ok && editor.properties.set_properties({{"node.enabled",false}}).ok,"Persist source-joint override");break;
        }
      }
      require(editor.timeline.set_current_frame(12).ok,"Save animated native scene");
      const auto clean_path=output.filePath("hooded-native-clean.vecto");
      require(editor.session.save(clean_path.toStdString()).ok,"Save clean native scene");
      const auto saved=DocumentCodec::encode(editor.session.document());
      require(editor.session.close(CloseChoice::discard).ok && editor.session.open(clean_path.toStdString()).ok,"Reopen clean native scene");
      window.sync_panels({});
      until([&]{const auto* linked=editor.session.document().raster.find_image(owner);return linked && linked->gltf_source;});
      require(DocumentCodec::encode(editor.session.document())==saved,"Clean reopen changed hierarchy identities or override");
      require(editor.timeline.set_current_frame(12).ok,"Restore animated export time after reopen");
      window.sync_panels({});capture_source("reopened-native.png");
      bool exported{};QString failure;
      FrameImageExport exporter(editor,&window,[&](QString){exported=true;},[&](QString message){failure=std::move(message);});
      const auto frame_path=output.filePath("animated-frame-12.png");filename(frame_path);
      exporter.save(editor.session.document().artboard().id,clean_path);
      until([&]{return QFileInfo::exists(frame_path) || !failure.isEmpty();},"Animated native output-camera export");
      require(failure.isEmpty() && !QImage(frame_path).isNull(),"Animated native export failed");(void)exported;
      std::fprintf(stdout,"Success: native timeline qualification, animated reopen/export and clean scene saved.\n");
      QApplication::exit(0);return;
    }
    const QPointF tracer(window.canvas().width()-24.,288.);
    QCursor::setPos(window.canvas().mapToGlobal(tracer.toPoint()));settle();
    pointer(window.canvas(),QEvent::MouseMove,tracer,Qt::NoButton,Qt::NoButton);
    // The owner removed the Path Tracer button tooltip; hovering it must not show one.
    require(window.canvas().toolTip().isEmpty(),"Path Tracer button must not show a tooltip");
    pointer(window.canvas(),QEvent::MouseButtonPress,tracer,Qt::LeftButton,Qt::LeftButton);
    pointer(window.canvas(),QEvent::MouseButtonRelease,tracer,Qt::LeftButton,Qt::NoButton);
    until([&]{return window.canvas().native_layers_ready();},"Native path tracer toggle presentation");
    Uuid mesh_proxy;std::size_t mesh_node{};
    for(const auto& group:editor.session.document().groups())if(group.gltf_proxy && group.gltf_proxy->reference==owner &&
        accepted.gltf_source->nodes[group.gltf_proxy->node].mesh) {mesh_proxy=group.id;mesh_node=group.gltf_proxy->node;break;}
    require(!mesh_proxy.empty(),"GLTF placement omitted selectable mesh proxies");
    HierarchyTree* tree{};for(auto* candidate:window.findChildren<QTreeView*>())
      if(auto* hierarchy=dynamic_cast<HierarchyTree*>(candidate)) {tree=hierarchy;break;}
    require(tree,"Missing production Object Manager");
    const auto mesh_row=tree->rowIndex(QString::fromStdString(mesh_proxy.text()));require(mesh_row.isValid(),"Missing named source mesh row");
    for(auto parent=mesh_row.parent();parent.isValid();parent=parent.parent())tree->expand(parent);
    tree->scrollTo(mesh_row);settle();const auto row_rect=tree->visualRect(mesh_row);
    const QPointF row_point(row_rect.left()+std::min(100,row_rect.width()/2),row_rect.center().y());
    pointer(*tree->viewport(),QEvent::MouseButtonPress,row_point,Qt::LeftButton,Qt::LeftButton);
    pointer(*tree->viewport(),QEvent::MouseButtonRelease,row_point,Qt::LeftButton,Qt::NoButton);
    require(editor.session.selection().primary==mesh_proxy,"Object Manager click did not select the source mesh");window.sync_panels({});settle();
    QHelpEvent source_hover(QEvent::ToolTip,row_point.toPoint(),tree->viewport()->mapToGlobal(row_point.toPoint()));
    QApplication::sendEvent(tree->viewport(),&source_hover);settle();
    require(QToolTip::text().contains("imported source object"),"Source object hierarchy help was not delivered");QToolTip::hideText();
    require(window.grab().save(output.filePath("hierarchy-ui.png")),"Save source hierarchy UI evidence");
    require(!window.canvas().source_transform_gizmo_visible(),"Locked source proxy exposes a misleading move gizmo");
    const auto spatial_before=DocumentCodec::encode(editor.session.document());
    auto* frame_selected=window.findChild<QAction*>("FrameSelected");require(frame_selected,"Missing native Frame Selected");
    frame_selected->trigger();window.canvas().submit_scene();settle();
    require(editor.frame.editor_camera() && DocumentCodec::encode(editor.session.document())==spatial_before,
        "Source mesh framing did not use disposable native spatial camera");
    auto* camera_menu=window.canvas().findChild<QMenu*>("CameraNavigationMenu");require(camera_menu,"Missing native camera menu");
    auto* orbit=camera_menu->findChild<QAction*>("CameraOrbitMode");
    auto* fly=camera_menu->findChild<QAction*>("CameraFlyMode");
    auto* edit_mode=camera_menu->findChild<QAction*>("CameraEditMode");require(orbit && fly && edit_mode,"Missing camera modes");
    const auto drag_camera=[&] {
      const QPointF p(window.canvas().rect().center());
      pointer(window.canvas(),QEvent::MouseButtonPress,p,Qt::LeftButton,Qt::LeftButton);
      pointer(window.canvas(),QEvent::MouseMove,p+QPointF(55,-20),Qt::NoButton,Qt::LeftButton);
      pointer(window.canvas(),QEvent::MouseButtonRelease,p+QPointF(55,-20),Qt::LeftButton,Qt::NoButton);
    };
    const auto framed=editor.frame.editor_camera()->camera.world_to_view;
    orbit->trigger();drag_camera();
    require(editor.frame.editor_camera()->camera.world_to_view!=framed && DocumentCodec::encode(editor.session.document())==spatial_before,
        "Orbit on mesh-only scene did not navigate without authoring");
    capture_source("native-orbit.png");
    fly->trigger();const auto orbit_view=editor.frame.editor_camera()->camera.world_to_view;drag_camera();
    require(editor.frame.editor_camera()->camera.world_to_view!=orbit_view,"Fly view did not turn through imported scene");
    edit_mode->trigger();window.canvas().return_to_output_camera();
    // Own camera via production menus; lock navigation to author its pose.
    auto* create_camera=window.findChild<QAction*>("CreateCamera");auto* activate_camera=window.findChild<QAction*>("MakeOutputCamera");
    require(create_camera && activate_camera,"Missing native camera commands");create_camera->trigger();
    const auto own_camera=editor.session.selection().primary;require(own_camera && own_camera!=initial_camera,"Own camera was not created");
    activate_camera->trigger();require(editor.session.document().artboard().output_camera==own_camera,"Own camera did not activate");
    const auto own_before=*editor.session.document().find_group(*own_camera);
    const QPointF lock(window.canvas().width()-24.,252.);
    pointer(window.canvas(),QEvent::MouseButtonPress,lock,Qt::LeftButton,Qt::LeftButton);
    pointer(window.canvas(),QEvent::MouseButtonRelease,lock,Qt::LeftButton,Qt::NoButton);
    orbit->trigger();drag_camera();
    require(*editor.session.document().find_group(*own_camera)!=own_before && !editor.frame.editor_camera(),
        "Locked native navigation did not author the active own camera");
    require(editor.session.undo().ok && *editor.session.document().find_group(*own_camera)==own_before,"Undo native camera navigation");
    edit_mode->trigger();
    // Restore the useful initial output view for exported proof, retaining the user's new camera.
    require(editor.cameras.make_output_camera(initial_camera).ok,"Restore framed output camera");window.canvas().return_to_output_camera();
    require(editor.session.set_selection(mesh_proxy).ok,"Restore source selection");window.sync_panels({});settle();
    auto* enabled=window.findChild<QCheckBox*>("attributeEnabled");
    auto* visible=window.findChild<QComboBox*>("attributeVisibility");
    require(enabled && visible,"Missing shared source visibility controls");
    for(QWidget* field:{static_cast<QWidget*>(enabled),static_cast<QWidget*>(visible)}) {
      expose(*field);require(field->isEnabled() && !field->toolTip().isEmpty(),"Source visibility field lacks registered help");
      QHelpEvent hover(QEvent::ToolTip,field->rect().center(),field->mapToGlobal(field->rect().center()));
      QApplication::sendEvent(field,&hover);settle();
      require(QToolTip::text().contains(field->toolTip().toHtmlEscaped()),"Source visibility hover not delivered");QToolTip::hideText();
    }
    const auto rendered_visible=[&] {
      for(const auto& item:editor.frame.scene().items)if(item.image_pixels)
        if(const auto frame=std::dynamic_pointer_cast<const GltfFrame>(item.image_pixels->external))
          return mesh_node<frame->node_visibility.size() && frame->node_visibility[mesh_node];
      throw std::runtime_error("GLTF source visibility frame missing");
    };
    require(rendered_visible(),"Source mesh unexpectedly hidden before edit");expose(*enabled);
    pointer(*enabled,QEvent::MouseButtonPress,QPointF(10,enabled->height()/2),Qt::LeftButton,Qt::LeftButton);
    pointer(*enabled,QEvent::MouseButtonRelease,QPointF(10,enabled->height()/2),Qt::LeftButton,Qt::NoButton);
    require(!editor.session.document().find_group(mesh_proxy)->enabled && !rendered_visible(),"Production source toggle did not invalidate rendering");
    capture_source("source-mesh-hidden.png");
    require(editor.session.undo().ok && rendered_visible(),"Undo source visibility did not restore rendering");
    capture_source("source-visible-after.png");
    require(editor.session.set_selection(owner).ok,"Restore reference inspector");window.sync_panels({});settle();
    require(!gltf_control<QComboBox>(window,"Gltf_gltf.imported_camera") && !gltf_control<QCheckBox>(window,"Gltf_gltf.ground"),
        "Native layer inspector exposes ignored reference-camera or ground controls");
    auto* speed=gltf_control<QDoubleSpinBox>(window,"Gltf_gltf.speed");require(speed,"Missing glTF speed field");expose(*speed);
    for(QWidget* hover_field:{static_cast<QWidget*>(speed),static_cast<QWidget*>(speed->findChild<QLineEdit*>())}) {
      require(hover_field,"Missing numeric hover target");
      QHelpEvent hover(QEvent::ToolTip,hover_field->rect().center(),hover_field->mapToGlobal(hover_field->rect().center()));
      QApplication::sendEvent(hover_field,&hover);settle();require(!QToolTip::text().isEmpty(),"Numeric child help not delivered");QToolTip::hideText();
    }
    const auto history=editor.session.undo_size();speed->setFocus();auto* edit=speed->findChild<QLineEdit*>();require(edit,"Missing speed editor");
    key(*edit,Qt::Key_A,Qt::ControlModifier);key(*edit,0,{},"50");key(*edit,Qt::Key_Return);speed->clearFocus();settle();
    require(editor.session.document().raster.find_image(owner)->gltf->speed==50 && editor.session.undo_size()==history+1,"Production numeric edit did not commit one undo step");
    require(editor.session.undo().ok && editor.session.document().raster.find_image(owner)->gltf->speed==100,"Undo production glTF field");
    require(editor.session.redo().ok,"Redo production glTF field");
    window.sync_panels({});settle();
    speed=gltf_control<QDoubleSpinBox>(window,"Gltf_gltf.speed");require(speed,"Missing refreshed speed field");expose(*speed);
    edit=speed->findChild<QLineEdit*>();require(edit,"Missing refreshed speed editor");
    const auto scrub_before=DocumentCodec::encode(editor.session.document());const auto scrub_history=editor.session.undo_size();
    const QPointF scrub_start(edit->rect().center());
    pointer(*edit,QEvent::MouseButtonPress,scrub_start,Qt::LeftButton,Qt::LeftButton);
    pointer(*edit,QEvent::MouseMove,scrub_start+QPointF(40,0),Qt::NoButton,Qt::LeftButton);
    require(editor.session.transaction_active(),"Production scrub did not start a gesture");
    key(*edit,Qt::Key_Escape);
    pointer(*edit,QEvent::MouseButtonRelease,scrub_start+QPointF(40,0),Qt::LeftButton,Qt::NoButton);
    require(DocumentCodec::encode(editor.session.document())==scrub_before && editor.session.undo_size()==scrub_history && !editor.session.transaction_active(),"Scrub Escape did not restore authored reference");
    pointer(*edit,QEvent::MouseButtonPress,scrub_start,Qt::LeftButton,Qt::LeftButton);
    pointer(*edit,QEvent::MouseMove,scrub_start+QPointF(40,0),Qt::NoButton,Qt::LeftButton);
    pointer(*edit,QEvent::MouseButtonRelease,scrub_start+QPointF(60,0),Qt::LeftButton,Qt::NoButton);
    require(editor.session.undo_size()==scrub_history+1 && DocumentCodec::encode(editor.session.document())!=scrub_before,"Scrub did not commit one undo step");
    require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==scrub_before,"Undo production scrub");
    require(editor.timeline.set_current_frame(24).ok,"Seek linked reference");
    window.sync_panels({});window.canvas().submit_scene();settle(500);record_metrics(window,"timeline-seek");

    paint_stroke();
    const auto document_path=output.filePath("animated-reference.vecto");
    require(editor.session.save(document_path.toStdString()).ok,"Save linked reference with paint");
    const auto saved=DocumentCodec::encode(editor.session.document());
    require(editor.session.close(CloseChoice::discard).ok && editor.session.open(document_path.toStdString()).ok,"Reopen linked glTF document");
    window.sync_panels({});
    until([&]{const auto* image=editor.session.document().raster.find_image(owner);return image && image->gltf_source;});
    require(DocumentCodec::encode(editor.session.document())==saved,"Reopen changed authored glTF or paint");
    window.showMaximized();settle(300);
    require(window.canvas().width()>=640 && window.canvas().height()>=480,"Canvas too small for framing evidence");
    window.canvas().submit_scene();until([&]{return window.canvas().native_layers_ready();},"Reopened native layer readiness");
    window.canvas().enable_diagnostic_capture(true);window.canvas().submit_scene();
    const auto capture=window.canvas().consume_diagnostic_frame();window.canvas().enable_diagnostic_capture(false);
    require(capture.has_value() && capture->width>=640 && capture->height>=480,"Missing full production canvas capture");
    QImage screen(capture->bgra_pixels.data(),int(capture->width),int(capture->height),int(capture->width*4),QImage::Format_ARGB32_Premultiplied);
    require(screen.save(output.filePath("canvas.png")),"Save glTF canvas evidence");
    bool exported{};QString failure;
    FrameImageExport exporter(editor,&window,[&](QString){exported=true;},[&](QString message){failure=std::move(message);});
    const auto frame_path=output.filePath("frame.png");filename(frame_path);
    exporter.save(editor.session.document().artboard().id,document_path);
    until([&]{return QFileInfo::exists(frame_path) || !failure.isEmpty();},"Final PNG export");
    require(failure.isEmpty(),qPrintable(failure));require(!QImage(frame_path).isNull(),"Final raster output is unreadable");
    (void)exported;
    require(editor.session.set_selection(owner).ok,"Select reference for picker");window.sync_panels({});settle();
    auto* create_light=window.findChild<QAction*>("CreateAreaLight");require(create_light,"Missing native light command");create_light->trigger();settle();
    require(!editor.session.document().area_lights.area_lights().empty(),"Native light was not created");
    auto* light_controls=window.findChild<QWidget*>("SolidObjectControls");require(light_controls,"Missing native light Object inspector");expose(*light_controls);window.sync_panels({});settle();
    auto* swatch=light_controls->findChild<QWidget*>("area_light.colorPopoverColorSamplerSwatch");require(swatch,"Missing native light color swatch");expose(*swatch);
    const auto color_before=color_artwork(editor.session.document());const auto color_history=editor.session.undo_size();
    pointer(*swatch,QEvent::MouseButtonPress,swatch->rect().center(),Qt::LeftButton,Qt::LeftButton);
    pointer(*swatch,QEvent::MouseButtonRelease,swatch->rect().center(),Qt::LeftButton,Qt::NoButton);
    QWidget* picker{};until([&]{for(auto* top:QApplication::topLevelWidgets())if(top->objectName()=="colorPickerPopover" && top->isVisible())picker=top;return picker;},"Open reference color picker");
    require(editor.session.transaction_active(),"Picker did not begin transaction on opening");
    QLineEdit* hex{};for(auto* field:picker->findChildren<QLineEdit*>())if(field->accessibleName()=="Hex color value")hex=field;
    require(hex,"Missing picker hex editor");hex->setFocus();settle();require(editor.session.transaction_active(),"Picker focus closed transaction");key(*hex,Qt::Key_A,Qt::ControlModifier);require(editor.session.transaction_active(),"Picker Select All closed transaction");key(*hex,0,{},"#CC8844");require(editor.session.transaction_active(),"Picker typing closed transaction");settle();
    require(editor.session.transaction_active(),"Picker did not preview a color transaction");
    auto* accept=picker->findChild<QAbstractButton*>("ColorPickerAccept");require(accept,"Missing picker accept button");accept->click();settle();
    require(editor.session.undo_size()==color_history+1 && color_artwork(editor.session.document())!=color_before,"Picker did not commit one undo step");
    require(editor.session.undo().ok && color_artwork(editor.session.document())==color_before,"Undo production picker");
    require(editor.session.undo().ok,"Remove light fixture");
    require(editor.creation.create_rectangle().ok,"Create heterogeneous selection companion");const auto rectangle=*editor.session.selection().primary;
    require(editor.session.set_selection({owner,rectangle},owner).ok,"Select glTF with rectangle");window.sync_panels({});settle();
    speed=gltf_control<QDoubleSpinBox>(window,"Gltf_gltf.speed");require(speed,"Missing heterogeneous glTF field");expose(*speed);
    edit=speed->findChild<QLineEdit*>();require(edit,"Missing heterogeneous editor");const auto mixed_before=DocumentCodec::encode(editor.session.document());
    speed->setFocus();key(*edit,Qt::Key_A,Qt::ControlModifier);key(*edit,0,{},"75");key(*edit,Qt::Key_Return);speed->clearFocus();settle();
    require(editor.session.document().raster.find_image(owner)->gltf->speed==75,"Heterogeneous edit did not reach reference");
    require(editor.session.undo().ok && DocumentCodec::encode(editor.session.document())==mixed_before,"Heterogeneous undo changed companion");
    require(editor.session.undo().ok,"Remove heterogeneous fixture");
    require(editor.session.set_selection(owner).ok,"Select linked reference");window.sync_panels({});settle();
    auto* relink_button=window.findChild<QPushButton*>("relinkImage");require(relink_button,"Missing Relink Media control");expose(*relink_button);
    filename(replacement);relink_button->click();until([&]{const auto* image=editor.session.document().raster.find_image(owner);return image && image->locator==replacement.toStdString();},"Relink accepted source path");
    require(QFile::remove(replacement),"Remove relink fixture");
    until([&]{for(auto* label:window.findChildren<QLabel*>())if(label->accessibleName()=="Linked media source and status" && label->text().contains("changed or missing"))return true;return false;},"Missing relink source diagnostic");
    require(QFile::copy(source,replacement),"Restore relink fixture");
    auto* update=window.findChild<QPushButton*>("updateImage");require(update,"Missing Update Media control");expose(*update);update->click();
    until([&]{const auto* image=editor.session.document().raster.find_image(owner);return image && image->digest==accepted.digest;},"Update restored source");
    require(editor.timeline.set_current_frame(48).ok,"Request frame before reference deletion");window.canvas().submit_scene();
    require(editor.session.new_document().ok,"Delete reference during renderer work");window.sync_panels({});window.canvas().submit_scene();
    require(!window.canvas().native_layers_ready(),"Deleted native scene retained render readiness");
    std::puts("Success: production Place, numeric undo, animated reference, real paint undo/redo, save/reopen and final PNG.");
    QApplication::exit(0);
  } catch(const std::exception& error) {std::fprintf(stderr,"glTF desktop workflow: %s\n",error.what());QApplication::exit(1);}
}
}
