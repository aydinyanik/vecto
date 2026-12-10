#include "material_artwork_smoke.hpp"
#include "desktop_window.hpp"
#include "product_canvas.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QJsonArray>
#include <QtCore/QTimer>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <cstdio>
#include <stdexcept>
namespace vecto_desktop {
namespace {
using namespace vecto::core;
void require(bool condition,const char* message) {if(!condition)throw std::runtime_error(message);}
void settle(int milliseconds) {QEventLoop loop;QTimer::singleShot(milliseconds,&loop,&QEventLoop::quit);loop.exec();}
}
QJsonObject material_artwork_smoke(VectoWindow& window,const QDir& directory) {
  auto& editor=window.editor();
  Uuid artwork;
  for(const auto& shape:editor.session.document().primitives())if(shape.name=="P7 artwork")artwork=shape.id;
  require(!artwork.empty(),"Missing P7 artwork fixture");
  require(!editor.session.document().surface_materials.all().tags.empty(),"Missing P7 material fixture");
  require(editor.session.set_selection(editor.session.document().surface_materials.all().tags.front().owner).ok,"Select textured mesh");
  window.canvas().frame_selected();
  require(editor.session.clear_selection().ok,"Clear evidence selection");
  const auto capture=[&](const QString& name) {
    window.canvas().submit_scene();window.sync_panels({});
    QElapsedTimer elapsed;elapsed.start();
    while(!window.canvas().native_layers_ready()) {
      require(elapsed.elapsed()<60000,window.canvas().native_layers_readiness().c_str());settle(20);
    }
    window.canvas().enable_diagnostic_capture(true);window.canvas().submit_scene();
    const auto frame=window.canvas().consume_diagnostic_frame();window.canvas().enable_diagnostic_capture(false);
    require(frame.has_value(),"Missing live artwork diagnostic frame");
    QImage image(frame->bgra_pixels.data(),int(frame->width),int(frame->height),int(frame->width*4),QImage::Format_ARGB32_Premultiplied);
    require(image.save(directory.filePath(name+".png")),"Save live artwork evidence");return image.copy();
  };
  const auto change=[&](Color color) {
    require(editor.properties.set_target_properties({{"appearance.base.fill.color",color}},{artwork},"Edit live artwork").ok,"Edit source artwork");
  };
  QJsonArray results;
  for(const auto* renderer:{"filament","path-tracer"}) {
    if(std::string_view(renderer)=="path-tracer") {
      const QPointF local(window.canvas().width()-24.,window.canvas().height()<270?168.:288.);
      const QPointF global(window.canvas().mapToGlobal(local.toPoint()));
      QMouseEvent press(QEvent::MouseButtonPress,local,global,Qt::LeftButton,Qt::LeftButton,{});
      QMouseEvent release(QEvent::MouseButtonRelease,local,global,Qt::LeftButton,Qt::NoButton,{});
      QApplication::sendEvent(&window.canvas(),&press);QApplication::sendEvent(&window.canvas(),&release);
    }
    change({240,30,20,255});
    if(qEnvironmentVariableIsSet("P10B_SCALE")) {
      require(editor.timeline.set_playing(true).ok,"Start interactive scale qualification");
      capture(QString::fromLatin1(renderer)+"-interactive");
      require(editor.timeline.set_playing(false).ok,"Stop interactive scale qualification");
      window.canvas().schedule_final_quality();settle(650);
    }
    const auto before=capture(QString::fromLatin1(renderer)+"-before");
    std::fprintf(stderr,"P8_EDIT_BEGIN renderer=%s\n",renderer);
    QElapsedTimer update;update.start();change({20,50,240,255});
    const auto after=capture(QString::fromLatin1(renderer)+"-after");
    const auto elapsed=update.elapsed();
    std::fprintf(stderr,"P8_EDIT_END renderer=%s\n",renderer);
    require(before.size()==after.size(),"Artwork capture dimensions changed");
    std::size_t changed{};
    for(int y=0;y<before.height();++y)for(int x=0;x<before.width();++x)if(before.pixel(x,y)!=after.pixel(x,y))++changed;
    require(changed>100,"Live artwork edit did not change renderer pixels");
    const auto readiness=window.canvas().native_layers_readiness();
    require(std::string_view(renderer)=="filament"?readiness.find("Filament")!=std::string::npos:readiness.find("enabled=1")!=std::string::npos,"Wrong evidence renderer");
    results.append(QJsonObject{{"renderer",renderer},{"changed_pixels",qint64(changed)},{"edit_to_settled_ms",elapsed},{"readiness",QString::fromStdString(readiness)}});
  }
  require(window.canvas().metrics().interactive_readbacks==0,"Live artwork introduced interactive readbacks");
  return {{"passed",true},{"renders",results},{"interactive_readbacks",0}};
}
}
