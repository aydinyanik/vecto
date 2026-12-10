#include "vecto/alembic/layer_3d_writer.hpp"

#include <Alembic/AbcCoreOgawa/All.h>
#include <Alembic/AbcGeom/All.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::alembic {
namespace {
namespace Abc = Alembic::Abc;
namespace Geom = Alembic::AbcGeom;
namespace fs = std::filesystem;
using core::Layer3DExportAttribute;
using core::Layer3DExportNode;
using core::Layer3DExportNodeKind;

// Vecto's artboard space to the export's: the Y-down, Z-away basis turned Y-up (a half turn
// about X, a proper rotation, so windings and handedness are kept), then Z-up when asked
// (a quarter turn about X), then scaled to the export unit.
struct Conversion final {
  std::array<double, 9> rotation{};  // Row-major.
  double scale{1};

  explicit Conversion(const core::Layer3DExportSettings& settings) {
    scale = core::layer_3d_export_units_per_pixel(settings);
    if (settings.up_axis == core::Layer3DExportUpAxis::z) rotation = {1, 0, 0, 0, 0, 1, 0, -1, 0};
    else rotation = {1, 0, 0, 0, -1, 0, 0, 0, -1};
  }
  [[nodiscard]] std::array<double, 3> direction(double x, double y, double z) const noexcept {
    const auto& r = rotation;
    return {r[0] * x + r[1] * y + r[2] * z, r[3] * x + r[4] * y + r[5] * z, r[6] * x + r[7] * y + r[8] * z};
  }
  [[nodiscard]] Imath::V3f point(const std::array<float, 3>& p) const noexcept {
    const auto d = direction(p[0], p[1], p[2]);
    return {float(d[0] * scale), float(d[1] * scale), float(d[2] * scale)};
  }
  [[nodiscard]] Imath::V3f vector(const std::array<float, 3>& v) const noexcept {
    const auto d = direction(v[0], v[1], v[2]);
    return {float(d[0]), float(d[1]), float(d[2])};
  }
  // R M R^T for the linear part, R t scaled for the translation, as Imath's row-vector matrix.
  [[nodiscard]] Imath::M44d matrix(const core::SpatialMatrix& value) const noexcept {
    const auto& m = value.m;
    const auto& r = rotation;
    double linear[9]{}, rotated[9]{};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        for (int k = 0; k < 3; ++k) linear[i * 3 + j] += r[i * 3 + k] * m[k * 4 + j];
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        for (int k = 0; k < 3; ++k) rotated[i * 3 + j] += linear[i * 3 + k] * r[j * 3 + k];
    const auto t = direction(m[3], m[7], m[11]);
    Imath::M44d result;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) result[j][i] = rotated[i * 3 + j];
    for (int i = 0; i < 3; ++i) {
      result[3][i] = t[std::size_t(i)] * scale;
      result[i][3] = 0;
    }
    result[3][3] = 1;
    return result;
  }
};

// Alembic names may hold anything but '/'; siblings must differ.
std::string object_name(const std::string& name) {
  std::string result;
  for (const char c : name) result.push_back(c == '/' || static_cast<unsigned char>(c) < 0x20 ? '_' : c);
  return result.empty() ? std::string("object") : result;
}

// Whether the triangles wind counter-clockwise seen from outside: the signed volume of a closed
// mesh, else agreement with its normals. Unknown (no volume, no normals) counts as yes.
bool counter_clockwise(const core::Layer3DExportMesh& mesh) {
  double volume = 0, agreement = 0;
  for (std::size_t face = 0; face + 2 < mesh.triangles.size(); face += 3) {
    const auto& a = mesh.positions[mesh.triangles[face]];
    const auto& b = mesh.positions[mesh.triangles[face + 1]];
    const auto& c = mesh.positions[mesh.triangles[face + 2]];
    const double u[3]{double(b[0]) - a[0], double(b[1]) - a[1], double(b[2]) - a[2]};
    const double v[3]{double(c[0]) - a[0], double(c[1]) - a[1], double(c[2]) - a[2]};
    const double n[3]{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    volume += a[0] * n[0] + a[1] * n[1] + a[2] * n[2];
    if (mesh.normals.size() == mesh.triangles.size())
      for (std::size_t corner = 0; corner < 3; ++corner) {
        const auto& normal = mesh.normals[face + corner];
        agreement += n[0] * normal[0] + n[1] * normal[1] + n[2] * normal[2];
      }
  }
  if (agreement != 0) return agreement > 0;
  return volume >= 0;
}

// One exported node: its transform, visibility and shape, created on first appearance.
struct NodeState final {
  std::optional<Geom::OXform> xform;
  std::optional<Geom::OVisibilityProperty> visibility;
  Geom::XformSample last_xform;
  Layer3DExportNodeKind kind{};
  std::optional<Geom::OCamera> camera;
  Geom::CameraSample last_camera;
  std::optional<Geom::OPolyMesh> mesh;
  std::optional<Geom::OPoints> points;
  std::optional<Geom::OCurves> curves;
  bool mesh_normals{}, mesh_uvs{}, mesh_colors{};
  std::optional<Geom::OC4fGeomParam> mesh_color;
  // Shape attributes by name, in first-sample order.
  std::map<std::string, Geom::OFloatGeomParam> floats;
  std::map<std::string, Geom::OV3fGeomParam> vectors;
  std::map<std::string, Geom::OC3fGeomParam> colors3;
  std::map<std::string, Geom::OC4fGeomParam> colors4;
  std::map<std::string, Geom::OQuatfGeomParam> quaternions;
  std::vector<std::string> attribute_order;
  std::map<std::string, unsigned> attribute_kinds;  // 0 float, 1 vector, 2 rgb, 3 rgba, 4 quaternion
  bool point_velocities{}, point_widths{}, curve_widths{};
  std::string name;
  std::int64_t last_frame{};
};

}  // namespace

struct Layer3DWriter::Impl final {
  fs::path path, part;
  core::Layer3DExportHeader header;
  Conversion conversion;
  std::optional<Abc::OArchive> archive;
  std::optional<Geom::OXform> root;
  std::unordered_map<std::string, NodeState> nodes;
  std::vector<std::string> order;  // Creation order, for holding absent nodes.
  std::map<std::string, std::vector<std::string>> sibling_names;  // By parent key.
  std::int64_t next_frame{};
  bool finished{};

  explicit Impl(const core::Layer3DExportHeader& value) : header(value), conversion(value.settings) {}

  Abc::OObject parent_of(const std::string& key) {
    if (key.empty()) return *root;
    const auto found = nodes.find(key);
    if (found == nodes.end() || !found->second.xform) return *root;
    return *found->second.xform;
  }
  std::uint32_t sampling_from(std::int64_t frame) {
    const double fps = header.fps;
    return archive->addTimeSampling(Abc::TimeSampling(1.0 / fps, double(frame) / fps));
  }
  std::string unique_name(const std::string& parent, const std::string& name) {
    auto& taken = sibling_names[parent];
    auto candidate = object_name(name);
    for (int suffix = 2; std::ranges::find(taken, candidate) != taken.end(); ++suffix)
      candidate = object_name(name) + "_" + std::to_string(suffix);
    taken.push_back(candidate);
    return candidate;
  }

  NodeState& create(const Layer3DExportNode& node, std::int64_t frame) {
    auto& state = nodes[node.key];
    const auto sampling = sampling_from(frame);
    state.name = unique_name(node.parent, node.name);
    state.kind = node.kind;
    state.xform.emplace(parent_of(node.parent), state.name, sampling);
    state.visibility.emplace(Geom::CreateVisibilityProperty(*state.xform, sampling));
    if (!node.role.empty()) {
      auto user = state.xform->getSchema().getUserProperties();
      Abc::OStringProperty role(user, "vecto_role");
      role.set(node.role);
    }
    const auto shape = state.name + "Shape";
    switch (node.kind) {
      case Layer3DExportNodeKind::camera: state.camera.emplace(*state.xform, shape, sampling); break;
      case Layer3DExportNodeKind::mesh: {
        state.mesh.emplace(*state.xform, shape, sampling);
        const auto& mesh = *node.mesh;
        state.mesh_normals = !mesh.normals.empty();
        state.mesh_uvs = !mesh.uvs.empty();
        state.mesh_colors = !mesh.colors.empty();
        if (state.mesh_colors)
          state.mesh_color.emplace(state.mesh->getSchema().getArbGeomParams(), "Cd", false, Geom::kFacevaryingScope, 1,
                                   sampling);
        break;
      }
      case Layer3DExportNodeKind::points: {
        state.points.emplace(*state.xform, shape, sampling);
        create_attributes(state, state.points->getSchema().getArbGeomParams(), node.points->attributes,
                          Geom::kVaryingScope, sampling);
        break;
      }
      case Layer3DExportNodeKind::curves: {
        state.curves.emplace(*state.xform, shape, sampling);
        create_attributes(state, state.curves->getSchema().getArbGeomParams(), node.curves->attributes,
                          Geom::kVertexScope, sampling);
        break;
      }
      case Layer3DExportNodeKind::null: break;
    }
    order.push_back(node.key);
    return state;
  }

  static void create_attributes(NodeState& state, Abc::OCompoundProperty arbitrary,
                                const std::vector<Layer3DExportAttribute>& attributes, Geom::GeometryScope scope,
                                std::uint32_t sampling) {
    for (const auto& attribute : attributes) {
      const auto& name = attribute.name;
      unsigned kind = 0;
      if (attribute.components == 1) {
        state.floats.emplace(name, Geom::OFloatGeomParam(arbitrary, name, false, scope, 1, sampling));
      } else if (attribute.components == 3 && attribute.color) {
        kind = 2;
        state.colors3.emplace(name, Geom::OC3fGeomParam(arbitrary, name, false, scope, 1, sampling));
      } else if (attribute.components == 3) {
        kind = 1;
        state.vectors.emplace(name, Geom::OV3fGeomParam(arbitrary, name, false, scope, 1, sampling));
      } else if (attribute.color) {
        kind = 3;
        state.colors4.emplace(name, Geom::OC4fGeomParam(arbitrary, name, false, scope, 1, sampling));
      } else {
        kind = 4;
        state.quaternions.emplace(name, Geom::OQuatfGeomParam(arbitrary, name, false, scope, 1, sampling));
      }
      state.attribute_order.push_back(name);
      state.attribute_kinds[name] = kind;
    }
  }

  // Writes every attribute the node was created with; one missing this frame gets no values.
  void write_attributes(NodeState& state, const std::vector<Layer3DExportAttribute>& attributes,
                        Geom::GeometryScope scope) const {
    for (const auto& name : state.attribute_order) {
      const auto found = std::ranges::find(attributes, name, &Layer3DExportAttribute::name);
      const std::vector<float> none;
      const auto& values = found != attributes.end() ? found->values : none;
      const bool vector = found != attributes.end() && found->vector;
      const bool scaled = found != attributes.end() && found->scaled;
      switch (state.attribute_kinds[name]) {
        case 0: {
          std::vector<float> converted(values);
          if (scaled)
            for (auto& value : converted) value = float(value * conversion.scale);
          state.floats.at(name).set(Geom::OFloatGeomParam::Sample(Abc::FloatArraySample(converted), scope));
          break;
        }
        case 1: {
          std::vector<Imath::V3f> converted;
          converted.reserve(values.size() / 3);
          for (std::size_t i = 0; i + 2 < values.size(); i += 3) {
            const std::array<float, 3> v{values[i], values[i + 1], values[i + 2]};
            converted.push_back(vector ? (scaled ? conversion.point(v) : conversion.vector(v))
                                       : Imath::V3f(v[0], v[1], v[2]));
          }
          state.vectors.at(name).set(Geom::OV3fGeomParam::Sample(Abc::V3fArraySample(converted), scope));
          break;
        }
        case 2: {
          std::vector<Imath::C3f> converted;
          converted.reserve(values.size() / 3);
          for (std::size_t i = 0; i + 2 < values.size(); i += 3)
            converted.emplace_back(values[i], values[i + 1], values[i + 2]);
          state.colors3.at(name).set(Geom::OC3fGeomParam::Sample(Abc::C3fArraySample(converted), scope));
          break;
        }
        case 3: {
          std::vector<Imath::C4f> converted;
          converted.reserve(values.size() / 4);
          for (std::size_t i = 0; i + 3 < values.size(); i += 4)
            converted.emplace_back(values[i], values[i + 1], values[i + 2], values[i + 3]);
          state.colors4.at(name).set(Geom::OC4fGeomParam::Sample(Abc::C4fArraySample(converted), scope));
          break;
        }
        default: {
          // Quaternions x, y, z, w: the axis turns with the space, the angle stays.
          std::vector<Imath::Quatf> converted;
          converted.reserve(values.size() / 4);
          for (std::size_t i = 0; i + 3 < values.size(); i += 4) {
            const auto axis = conversion.vector({values[i], values[i + 1], values[i + 2]});
            converted.emplace_back(values[i + 3], axis);
          }
          state.quaternions.at(name).set(Geom::OQuatfGeomParam::Sample(Abc::QuatfArraySample(converted), scope));
          break;
        }
      }
    }
  }

  void write_camera(NodeState& state, const core::Layer3DExportCamera& camera) {
    // The gate Vecto renders (its complete-gate fit of the artboard), as square-pixel film without
    // overscan or squeeze: every application's film fit then frames the artboard identically.
    const auto& lens = camera.lens;
    const auto& in = camera.intrinsics;
    Geom::CameraSample sample;
    const double focal = lens.focal_length;
    const double horizontal = in.fx > 0 ? focal * camera.width / (10 * in.fx) : lens.horizontal_aperture;
    const double vertical = in.fy > 0 ? focal * camera.height / (10 * in.fy) : lens.vertical_aperture;
    const double offset_x = camera.width > 0 ? 1 - 2 * in.cx / camera.width : 0;
    const double aspect_y = horizontal > 0 ? vertical / horizontal : 1;
    const double offset_y = camera.height > 0 ? 2 * aspect_y * in.cy / camera.height - aspect_y : 0;
    sample.setFocalLength(focal);
    sample.setHorizontalAperture(horizontal);
    sample.setVerticalAperture(vertical);
    sample.setHorizontalFilmOffset(offset_x * horizontal / 2);
    sample.setVerticalFilmOffset(offset_y * horizontal / 2);
    sample.setLensSqueezeRatio(1);
    const double units = core::layer_3d_export_units_per_centimeter(header.settings);
    sample.setNearClippingPlane(lens.near_clip * units);
    sample.setFarClippingPlane(lens.far_clip * units);
    sample.setFStop(lens.f_stop);
    sample.setFocusDistance(lens.focus_distance * units);
    state.camera->getSchema().set(sample);
    state.last_camera = sample;
  }

  void write_mesh(NodeState& state, const core::Layer3DExportMesh& mesh) {
    // Alembic faces wind clockwise seen from outside.
    const bool reverse = counter_clockwise(mesh);
    const auto corner = [&](std::size_t face, std::size_t k) { return face * 3 + (reverse ? 2 - k : k); };
    std::vector<Imath::V3f> positions;
    positions.reserve(mesh.positions.size());
    for (const auto& p : mesh.positions) positions.push_back(conversion.point(p));
    const auto faces = mesh.triangles.size() / 3;
    std::vector<std::int32_t> indices(faces * 3), counts(faces, 3);
    for (std::size_t face = 0; face < faces; ++face)
      for (std::size_t k = 0; k < 3; ++k) indices[face * 3 + k] = std::int32_t(mesh.triangles[corner(face, k)]);
    std::vector<Imath::V3f> normals;
    if (state.mesh_normals) {
      normals.resize(faces * 3);
      if (mesh.normals.size() == faces * 3)
        for (std::size_t face = 0; face < faces; ++face)
          for (std::size_t k = 0; k < 3; ++k) normals[face * 3 + k] = conversion.vector(mesh.normals[corner(face, k)]);
    }
    std::vector<Imath::V2f> uvs;
    if (state.mesh_uvs) {
      uvs.resize(faces * 3);
      if (mesh.uvs.size() == faces * 3)
        for (std::size_t face = 0; face < faces; ++face)
          for (std::size_t k = 0; k < 3; ++k) {
            const auto& uv = mesh.uvs[corner(face, k)];
            uvs[face * 3 + k] = {uv[0], 1 - uv[1]};  // Alembic UVs grow upward.
          }
    }
    Geom::OPolyMeshSchema::Sample sample{Abc::P3fArraySample{positions}, Abc::Int32ArraySample{indices},
                                         Abc::Int32ArraySample{counts}};
    if (state.mesh_uvs) sample.setUVs(Geom::OV2fGeomParam::Sample(Abc::V2fArraySample(uvs), Geom::kFacevaryingScope));
    if (state.mesh_normals)
      sample.setNormals(Geom::ON3fGeomParam::Sample(Abc::N3fArraySample(normals), Geom::kFacevaryingScope));
    state.mesh->getSchema().set(sample);
    if (state.mesh_colors) {
      std::vector<Imath::C4f> colors(faces * 3, Imath::C4f(1, 1, 1, 1));
      if (mesh.colors.size() == faces * 3)
        for (std::size_t face = 0; face < faces; ++face)
          for (std::size_t k = 0; k < 3; ++k) {
            const auto& c = mesh.colors[corner(face, k)];
            colors[face * 3 + k] = {c[0], c[1], c[2], c[3]};
          }
      state.mesh_color->set(Geom::OC4fGeomParam::Sample(Abc::C4fArraySample(colors), Geom::kFacevaryingScope));
    }
    if (!mesh.material.empty() && !state.mesh->getSchema().hasFaceSet(object_name(mesh.material))) {
      std::vector<std::int32_t> all(faces);
      for (std::size_t face = 0; face < faces; ++face) all[face] = std::int32_t(face);
      auto set = state.mesh->getSchema().createFaceSet(object_name(mesh.material));
      set.getSchema().set(Geom::OFaceSetSchema::Sample(Abc::Int32ArraySample(all)));
    }
  }

  void write_points(NodeState& state, const core::Layer3DExportPoints& points) {
    // A particle system often starts empty. Alembic creates velocities and widths on the first
    // sample that has them and gives the earlier samples none, so switch them on when data appears.
    state.point_velocities = state.point_velocities || !points.velocities.empty();
    state.point_widths = state.point_widths || !points.widths.empty();
    std::vector<Imath::V3f> positions, velocities;
    positions.reserve(points.positions.size());
    for (const auto& p : points.positions) positions.push_back(conversion.point(p));
    if (state.point_velocities) {
      velocities.resize(positions.size());
      if (points.velocities.size() == positions.size())
        for (std::size_t i = 0; i < positions.size(); ++i) velocities[i] = conversion.point(points.velocities[i]);
    }
    std::vector<std::uint64_t> ids(points.ids);
    ids.resize(positions.size());
    std::vector<float> widths;
    if (state.point_widths) {
      widths.resize(positions.size());
      if (points.widths.size() == positions.size())
        for (std::size_t i = 0; i < widths.size(); ++i) widths[i] = float(points.widths[i] * conversion.scale);
    }
    Geom::OPointsSchema::Sample sample{Abc::P3fArraySample{positions}, Abc::UInt64ArraySample{ids}};
    if (state.point_velocities) sample.setVelocities(Abc::V3fArraySample(velocities));
    if (state.point_widths)
      sample.setWidths(Geom::OFloatGeomParam::Sample(Abc::FloatArraySample(widths), Geom::kVaryingScope));
    state.points->getSchema().set(sample);
    write_attributes(state, points.attributes, Geom::kVaryingScope);
  }

  void write_curves(NodeState& state, const core::Layer3DExportCurves& curves) {
    state.curve_widths = state.curve_widths || !curves.widths.empty();
    std::vector<Imath::V3f> positions;
    positions.reserve(curves.positions.size());
    for (const auto& p : curves.positions) positions.push_back(conversion.point(p));
    std::vector<float> widths;
    if (state.curve_widths) {
      widths.resize(positions.size());
      if (curves.widths.size() == positions.size())
        for (std::size_t i = 0; i < widths.size(); ++i) widths[i] = float(curves.widths[i] * conversion.scale);
    }
    Geom::OCurvesSchema::Sample sample(Abc::P3fArraySample(positions), Abc::Int32ArraySample(curves.counts),
                                       Geom::kLinear, Geom::kNonPeriodic);
    // Linear curves have no basis. The default Bezier basis makes readers such as Blender
    // group every three points into one control point, joining each trail to the next.
    sample.setBasis(Geom::kNoBasis);
    if (state.curve_widths)
      sample.setWidths(Geom::OFloatGeomParam::Sample(Abc::FloatArraySample(widths), Geom::kVertexScope));
    state.curves->getSchema().set(sample);
    write_attributes(state, curves.attributes, Geom::kVertexScope);
  }

  void write(NodeState& state, const Layer3DExportNode& node, std::int64_t frame) {
    Geom::XformSample transform;
    transform.setMatrix(conversion.matrix(node.local));
    state.xform->getSchema().set(transform);
    state.last_xform = transform;
    state.visibility->set(static_cast<std::int8_t>(node.visible ? Geom::kVisibilityVisible : Geom::kVisibilityHidden));
    if (state.camera && node.camera) write_camera(state, *node.camera);
    if (state.mesh && node.mesh) write_mesh(state, *node.mesh);
    if (state.points && node.points) write_points(state, *node.points);
    if (state.curves && node.curves) write_curves(state, *node.curves);
    state.last_frame = frame;
  }

  // An absent node keeps its last sample, hidden.
  void hold(NodeState& state, std::int64_t frame) {
    state.xform->getSchema().set(state.last_xform);
    state.visibility->set(static_cast<std::int8_t>(Geom::kVisibilityHidden));
    if (state.camera) state.camera->getSchema().set(state.last_camera);
    if (state.mesh) {
      state.mesh->getSchema().setFromPrevious();
      if (state.mesh_color) state.mesh_color->setFromPrevious();
    }
    if (state.points) state.points->getSchema().setFromPrevious();
    if (state.curves) state.curves->getSchema().setFromPrevious();
    for (auto& [name, param] : state.floats) param.setFromPrevious();
    for (auto& [name, param] : state.vectors) param.setFromPrevious();
    for (auto& [name, param] : state.colors3) param.setFromPrevious();
    for (auto& [name, param] : state.colors4) param.setFromPrevious();
    for (auto& [name, param] : state.quaternions) param.setFromPrevious();
    state.last_frame = frame;
  }

  void close() {
    nodes.clear();
    root.reset();
    archive.reset();
  }
};

Layer3DWriter::Layer3DWriter(fs::path path, const core::Layer3DExportHeader& header)
    : impl_(std::make_unique<Impl>(header)) {
  if (!(header.fps > 0)) throw std::runtime_error("The artboard has no frame rate");
  impl_->path = std::move(path);
  impl_->part = impl_->path;
  impl_->part += ".part";
  impl_->next_frame = header.first_frame;
  try {
    impl_->archive.emplace(Alembic::AbcCoreOgawa::WriteArchive(), impl_->part.string(), Abc::MetaData(),
                           Abc::ErrorHandler::kThrowPolicy);
    impl_->archive->setCompressionHint(1);
    const auto sampling = impl_->sampling_from(header.first_frame);
    impl_->root.emplace(impl_->archive->getTop(), object_name(header.layer_name), sampling);
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string("Cannot write the Alembic file: ") + error.what());
  }
}

Layer3DWriter::~Layer3DWriter() {
  if (impl_->finished) return;
  try {
    impl_->close();
  } catch (...) {
  }
  std::error_code error;
  fs::remove(impl_->part, error);
}

void Layer3DWriter::add(const core::Layer3DExportFrame& frame) {
  auto& self = *impl_;
  if (frame.frame != self.next_frame) throw std::runtime_error("Alembic frames must follow each other");
  try {
    Geom::XformSample identity;
    self.root->getSchema().set(identity);
    for (const auto& node : frame.nodes) {
      auto found = self.nodes.find(node.key);
      auto& state = found != self.nodes.end() ? found->second : self.create(node, frame.frame);
      if (state.kind != node.kind) continue;  // A key keeps its first kind.
      self.write(state, node, frame.frame);
    }
    for (const auto& key : self.order) {
      auto& state = self.nodes.at(key);
      if (state.last_frame != frame.frame) self.hold(state, frame.frame);
    }
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string("Writing the Alembic file failed: ") + error.what());
  }
  ++self.next_frame;
}

void Layer3DWriter::finish() {
  try {
    impl_->close();
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string("Writing the Alembic file failed: ") + error.what());
  }
  std::error_code error;
  fs::rename(impl_->part, impl_->path, error);
  if (error) {
    fs::remove(impl_->part, error);
    throw std::runtime_error("Cannot publish the Alembic file; check the folder is writable");
  }
  impl_->finished = true;
}
}  // namespace vecto::alembic
