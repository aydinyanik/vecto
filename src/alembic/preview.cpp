#include "vecto/alembic/preview.hpp"
#include "vecto/alembic/reader.hpp"
#include <Alembic/AbcGeom/All.h>
#include <Alembic/AbcCoreOgawa/All.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::alembic {
namespace {
namespace Abc = Alembic::Abc;
namespace Geom = Alembic::AbcGeom;
struct Reader {
  PreviewScene scene;
  std::stop_token stop;
  std::size_t objects{};
  void check() const { if (stop.stop_requested()) throw std::runtime_error("Preview cancelled"); }
  unsigned point(const Imath::V3d& local, const Imath::M44d& world) {
    check();
    if (scene.points.size() >= 200000) throw std::runtime_error("3D preview exceeds its 200,000 vertex limit");
    Imath::V3d p; world.multVecMatrix(local, p);
    PreviewScene::Point value{p.x, p.y, p.z};
    for (unsigned i = 0; i < 3; ++i) {
      if (!std::isfinite(value[i])) throw std::runtime_error("Nonfinite 3D preview position");
      if (scene.points.empty()) scene.minimum[i] = scene.maximum[i] = value[i];
      else { scene.minimum[i] = std::min(scene.minimum[i], value[i]); scene.maximum[i] = std::max(scene.maximum[i], value[i]); }
    }
    scene.points.push_back(value); return static_cast<unsigned>(scene.points.size() - 1);
  }
  void edge(unsigned a, unsigned b) {
    if (scene.edges.size() >= 300000) throw std::runtime_error("3D preview exceeds its 300,000 edge limit");
    scene.edges.push_back({a, b});
  }
  template<class Sample> void mesh(const Sample& sample, const Imath::M44d& world) {
    const auto positions = sample.getPositions(); const auto indices = sample.getFaceIndices(); const auto counts = sample.getFaceCounts();
    if (!positions || !indices || !counts) return;
    const auto base = static_cast<unsigned>(scene.points.size());
    for (std::size_t i = 0; i < positions->size(); ++i) point(Imath::V3d((*positions)[i]), world);
    std::size_t cursor{};
    for (std::size_t face = 0; face < counts->size(); ++face) {
      const auto count = (*counts)[face];
      check();
      if (count < 0 || std::size_t(count) > indices->size() - cursor) throw std::runtime_error("Invalid Alembic preview topology");
      for (int i = 0; i < count; ++i) {
        const auto a = (*indices)[cursor + i], b = (*indices)[cursor + (i + 1) % count];
        if (a < 0 || b < 0 || std::size_t(a) >= positions->size() || std::size_t(b) >= positions->size())
          throw std::runtime_error("Invalid Alembic preview vertex index");
        edge(base + unsigned(a), base + unsigned(b));
        // Triangles/quads only: arbitrary n-gons retain their accurate boundary.
        if ((count == 3 || count == 4) && i >= 2) {
          if (scene.triangles.size() >= 100000) throw std::runtime_error("3D preview exceeds its 100,000 triangle limit");
          scene.triangles.push_back({base + unsigned((*indices)[cursor]), base + unsigned((*indices)[cursor + i - 1]), base + unsigned(a)});
        }
      }
      cursor += std::size_t(count);
    }
  }
  void visit(Abc::IObject object, Imath::M44d world, unsigned depth = 0) {
    check();
    if (++objects > 100000 || depth > 256) throw std::runtime_error("Alembic preview hierarchy exceeds its limit");
    const auto& header = object.getHeader();
    if (Geom::IXform::matches(header)) {
      Geom::IXform xform(object, Abc::kWrapExisting); Geom::XformSample sample; xform.getSchema().get(sample);
      world = sample.getInheritsXforms() ? sample.getMatrix() * world : sample.getMatrix();
    } else if (Geom::IPolyMesh::matches(header)) {
      Geom::IPolyMesh mesh_object(object, Abc::kWrapExisting); Geom::IPolyMeshSchema::Sample sample;
      if (mesh_object.getSchema().getNumSamples()) { mesh_object.getSchema().get(sample); mesh(sample, world); }
    } else if (Geom::ISubD::matches(header)) {
      Geom::ISubD mesh_object(object, Abc::kWrapExisting); Geom::ISubDSchema::Sample sample;
      if (mesh_object.getSchema().getNumSamples()) { mesh_object.getSchema().get(sample); mesh(sample, world); }
    } else if (Geom::ICurves::matches(header)) {
      Geom::ICurves curves(object, Abc::kWrapExisting); Geom::ICurvesSchema::Sample sample; curves.getSchema().get(sample);
      const auto positions = sample.getPositions(); const auto counts = sample.getCurvesNumVertices();
      if (positions && counts) {
        const auto base = static_cast<unsigned>(scene.points.size());
        for (std::size_t i = 0; i < positions->size(); ++i) point(Imath::V3d((*positions)[i]), world);
        std::size_t cursor{};
        for (std::size_t curve = 0; curve < counts->size(); ++curve) {
          const auto count = (*counts)[curve];
          if (count < 0 || std::size_t(count) > positions->size() - cursor) throw std::runtime_error("Invalid Alembic preview curve");
          for (int i = 1; i < count; ++i) edge(base + unsigned(cursor + i - 1), base + unsigned(cursor + i));
          if (count > 2 && sample.getWrap() == Geom::kPeriodic) edge(base + unsigned(cursor + count - 1), base + unsigned(cursor));
          cursor += std::size_t(count);
        }
      }
    } else if (Geom::IPoints::matches(header)) {
      Geom::IPoints points(object, Abc::kWrapExisting); Geom::IPointsSchema::Sample sample; points.getSchema().get(sample);
      if (const auto positions = sample.getPositions())
        for (std::size_t i = 0; i < positions->size(); ++i) scene.point_cloud.push_back(point(Imath::V3d((*positions)[i]), world));
    } else if (Geom::ICamera::matches(header)) {
      Geom::ICamera camera(object, Abc::kWrapExisting); Geom::CameraSample sample; camera.getSchema().get(sample);
      const double depth_cm = 10, focal = std::max(0.001, sample.getFocalLength());
      const double x = depth_cm * sample.getHorizontalAperture() * 10 / (2 * focal);
      const double y = depth_cm * sample.getVerticalAperture() * 10 / (2 * focal);
      const auto origin = point({0, 0, 0}, world);
      for (const auto& p : {Imath::V3d(-x, -y, -depth_cm), Imath::V3d(x, -y, -depth_cm), Imath::V3d(x, y, -depth_cm), Imath::V3d(-x, y, -depth_cm)}) point(p, world);
      for (unsigned i = 0; i < 4; ++i) { edge(origin, origin + i + 1); edge(origin + i + 1, origin + (i + 1) % 4 + 1); }
    }
    for (std::size_t i = 0; i < object.getNumChildren(); ++i) visit(object.getChild(i), world, depth + 1);
  }
};
}
std::shared_ptr<const PreviewScene> read_preview(const std::filesystem::path& path, std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
  if (std::filesystem::file_size(path) > (256ULL << 20)) throw std::runtime_error("Alembic exceeds the 256 MiB preview source limit");
  const auto before = fingerprint(path);
  const auto utf8 = path.u8string();
  Abc::IArchive archive(Alembic::AbcCoreOgawa::ReadArchive(), std::string(utf8.begin(), utf8.end()), Abc::ErrorHandler::kThrowPolicy);
  Reader reader{{}, stop, 0}; reader.visit(archive.getTop(), Imath::M44d{});
  if (reader.scene.points.empty()) throw std::runtime_error("No mesh, curves, points or cameras to preview");
  if (fingerprint(path) != before) throw std::runtime_error("Alembic changed while preparing its preview");
  return std::make_shared<const PreviewScene>(std::move(reader.scene));
}
}
