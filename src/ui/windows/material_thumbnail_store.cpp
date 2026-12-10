#include "material_thumbnail_store.hpp"
#include "material_preview_mesh.hpp"
#include "material_preview_model.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/shader_program.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QDataStream>
#include <QtCore/QIODevice>
#include <cmath>
#include <numbers>
namespace vecto::ui::windows {
namespace {
// A sphere at thumbnail detail (the 3D Preview panel's, 24 segments, 16 rings). The look is
// the resolved Material, which reads its textures from its own sources, never from this file.
std::shared_ptr<const core::GltfSource> preview_source() {
  auto source=std::make_shared<core::GltfSource>();
  source->materials.emplace_back();
  auto mesh=material_preview_primitive(MaterialPreviewMesh::sphere,24,16);
  source->vertices=mesh.vertices.size();source->triangles=mesh.indices.size()/3;
  source->meshes.push_back({"Material preview",{std::move(mesh)},{}});
  core::GltfNode node;node.mesh=0;source->nodes.push_back(node);
  source->scenes.push_back({"Preview",{0}});
  return source;
}
QImage render(const core::ResolvedSurfaceMaterial& material) {
  core::GltfFrame frame;frame.source=preview_source();frame.width=frame.height=96;
  frame.surface_materials=material_preview_surfaces(*frame.source,material);
  frame.settings.ground=false;frame.settings.shadows=false;frame.settings.clip=-1;
  // Explicit thumbnail camera, not the document/reference camera.
  frame.native_camera=true;frame.camera_world=core::kGltfIdentity;frame.camera_world[11]=3.4;
  core::GltfCamera camera;camera.yfov=.72;camera.near_plane=.01;camera.far_plane=20;
  frame.projection=core::gltf_camera_projection(camera,1);frame.near_plane=.01;frame.far_plane=20;
  const auto pixels=frame.cpu_pixels();
  if(!pixels || pixels->half_rgba.size()!=96*96)throw std::runtime_error("Material preview renderer returned no pixels");
  std::vector<std::array<float,4>> rgba;rgba.reserve(pixels->half_rgba.size());
  for(const auto& pixel:pixels->half_rgba)rgba.push_back({core::half_to_float(pixel[0]),core::half_to_float(pixel[1]),core::half_to_float(pixel[2]),core::half_to_float(pixel[3])});
  color::Processor(color::Direction::working_to_srgb).apply(rgba,true);
  QImage image(96,96,QImage::Format_RGBA8888_Premultiplied);
  for(int y=0;y<96;++y)for(int x=0;x<96;++x) {
    const auto& pixel=rgba[std::size_t(y*96+x)];const float alpha=std::clamp(pixel[3],0.F,1.F);
    auto* out=image.scanLine(y)+x*4;
    for(int c=0;c<4;++c)out[c]=uchar(std::lround(255*(c==3?alpha:std::clamp(pixel[c],0.F,alpha))));
  }
  // Cache artwork only. Shared chip painting supplies live theme chrome without
  // rerendering the material or retaining a second image for each Interface theme.
  return image;
}
}
MaterialThumbnailStore::MaterialThumbnailStore(QObject* parent):QObject(parent) {pool_.setMaxThreadCount(1);}
MaterialThumbnailStore::~MaterialThumbnailStore() {pool_.waitForDone();}
QString MaterialThumbnailStore::key(const core::ResolvedSurfaceMaterial& resolved,const QString& revision) {
  const auto& m=resolved.surface;
  QByteArray bytes;QDataStream data(&bytes,QIODevice::WriteOnly);data<<revision;
  // A graph's look: its program's hashes and the revisions of the files it reads.
  if(const auto& program=resolved.program.program) {
    data<<quint64(program->structure_hash)<<quint64(program->values_hash);
    for(const auto& texture:resolved.program_textures)
      data<<QString::fromStdString(texture.binding.image_revision)<<QString::fromStdString(texture.binding.artboard)
          <<qint64(texture.binding.texture?std::int64_t(*texture.binding.texture):-1);
  }
  for(float v:m.base_color)data<<v;
  for(float v:m.emissive)data<<v;
  data<<m.metallic<<m.roughness<<m.alpha_cutoff<<m.double_sided<<m.unlit<<int(m.alpha);
  data<<m.coat<<m.transmission<<m.ior<<m.subsurface_weight<<m.subsurface_radius;
  data<<m.displacement_scale<<m.displacement_midlevel<<m.displacement_offset<<m.occlusion_strength;
  data<<m.diffuse_roughness<<m.specular<<m.coat_roughness<<m.coat_ior<<m.coat_darkening
      <<m.transmission_depth<<m.thin_film<<m.thin_film_thickness<<m.thin_film_ior;
  for(const auto* rgb:{&m.specular_color,&m.coat_color,&m.transmission_color})
    for(float v:*rgb)data<<v;
  return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}
QImage MaterialThumbnailStore::lookup(const QString& key) const {const auto* image=images_.object(key);return image?*image:QImage{};}
void MaterialThumbnailStore::request(QString key,core::ResolvedSurfaceMaterial material) {
  if(busy_ || images_.contains(key) || failures_.contains(key))return;
  busy_=true;
  pool_.start([this,key=std::move(key),material=std::move(material)] {
    QImage image;QString error;
    try {image=render(material);}catch(const std::exception& e){error=QString::fromUtf8(e.what());}
    QMetaObject::invokeMethod(this,[this,key,image,error] {
      busy_=false;
      if(error.isEmpty())images_.insert(key,new QImage(image),int(image.sizeInBytes()));
      else {failures_.insert(key,new QString(error));if(failed)failed(error);}
    },Qt::QueuedConnection);
  });
}
}
