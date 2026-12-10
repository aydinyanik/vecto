#include "vecto/alembic/reader.hpp"
#include <Alembic/AbcGeom/All.h>
#include <Alembic/AbcCoreOgawa/All.h>
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace vecto::alembic {
namespace {
namespace Abc = Alembic::Abc;
namespace Geom = Alembic::AbcGeom;
using namespace core;
struct Budget {
  ReadLimits limits;
  std::stop_token stop;
  std::size_t bytes{}, paths{}, samples{};
  void check(std::size_t amount = 0, bool sample = false) {
    if (stop.stop_requested()) throw std::runtime_error("Alembic import cancelled");
    if (amount > limits.bytes - bytes || (sample && ++samples > limits.samples))
      throw std::runtime_error("Alembic camera extraction exceeds its memory/sample budget");
    bytes += amount;
  }
};
AlembicOperationKind operation_kind(Geom::XformOperationType kind) {
  switch (kind) {
    case Geom::kTranslateOperation: return AlembicOperationKind::translate;
    case Geom::kScaleOperation: return AlembicOperationKind::scale;
    case Geom::kRotateOperation: return AlembicOperationKind::rotate;
    case Geom::kRotateXOperation: return AlembicOperationKind::rotate_x;
    case Geom::kRotateYOperation: return AlembicOperationKind::rotate_y;
    case Geom::kRotateZOperation: return AlembicOperationKind::rotate_z;
    case Geom::kMatrixOperation: return AlembicOperationKind::matrix;
    default: throw std::runtime_error("Unsupported Alembic transform operation");
  }
}
double sample_time(const Abc::TimeSamplingPtr& sampling, std::size_t i) {
  const double time = sampling->getSampleTime(i);
  if (!std::isfinite(time)) throw std::runtime_error("Nonfinite Alembic sample time");
  return time;
}
void read_transform(Abc::IObject object, AlembicSourceNode& node, Budget& budget) {
  Geom::IXform xform(object, Abc::kWrapExisting);
  auto& schema = xform.getSchema();
  for (std::size_t i = 0; i < schema.getNumSamples(); ++i) {
    budget.check(sizeof(AlembicTransformSample), true);
    Geom::XformSample sample;
    schema.get(sample, Abc::ISampleSelector(static_cast<Abc::index_t>(i)));
    AlembicTransformSample value;
    value.seconds = sample_time(schema.getTimeSampling(), i);
    value.inherits = sample.getInheritsXforms();
    const auto matrix = sample.getMatrix();
    // Imath uses row vectors; the core uses column vectors. Never decompose TRS.
    for (unsigned r = 0; r < 4; ++r) for (unsigned c = 0; c < 4; ++c) {
      value.matrix[r * 4 + c] = matrix[c][r];
      if (!std::isfinite(matrix[c][r])) throw std::runtime_error("Nonfinite Alembic transform: " + node.path);
    }
    if (value.matrix[12] != 0 || value.matrix[13] != 0 || value.matrix[14] != 0 || value.matrix[15] != 1)
      throw std::runtime_error("Projective Alembic transform is unsupported: " + node.path);
    for (std::size_t j = 0; j < sample.getNumOps(); ++j) {
      const auto op = sample.getOp(j);
      budget.check(sizeof(AlembicOperation) + op.getNumChannels() * sizeof(double));
      AlembicOperation operation{operation_kind(op.getType()), op.getHint(), {}};
      for (std::size_t k = 0; k < op.getNumChannels(); ++k) {
        const auto channel = operation.kind == AlembicOperationKind::matrix ? (k % 4) * 4 + k / 4 : k;
        const auto number = op.getChannelValue(channel);
        if (!std::isfinite(number)) throw std::runtime_error("Nonfinite Alembic channel: " + node.path);
        operation.channels.push_back(number);
      }
      value.operations.push_back(std::move(operation));
    }
    node.transforms.push_back(std::move(value));
  }
}
void read_camera(Abc::IObject object, AlembicSourceNode& node, Budget& budget) {
  Geom::ICamera camera(object, Abc::kWrapExisting);
  auto& schema = camera.getSchema();
  for (std::size_t i = 0; i < schema.getNumSamples(); ++i) {
    budget.check(sizeof(AlembicCameraSample), true);
    Geom::CameraSample sample;
    schema.get(sample, Abc::ISampleSelector(static_cast<Abc::index_t>(i)));
    if (sample.getNumOps()) throw std::runtime_error("Camera filmback operations are unsupported: " + node.path);
    AlembicCameraSample value;
    value.seconds = sample_time(schema.getTimeSampling(), i);
    auto& lens = value.lens;
    // Alembic 1.8.9 CameraSample.h: focal length mm; apertures/offsets cm;
    // clipping/focus cm. Initial interpretation is centimeters throughout.
    lens.focal_length = sample.getFocalLength();
    lens.horizontal_aperture = sample.getHorizontalAperture();
    lens.vertical_aperture = sample.getVerticalAperture();
    lens.horizontal_film_offset = sample.getHorizontalFilmOffset();
    lens.vertical_film_offset = sample.getVerticalFilmOffset();
    lens.lens_squeeze_ratio = sample.getLensSqueezeRatio();
    lens.overscan_left = sample.getOverScanLeft(); lens.overscan_right = sample.getOverScanRight();
    lens.overscan_top = sample.getOverScanTop(); lens.overscan_bottom = sample.getOverScanBottom();
    lens.near_clip = sample.getNearClippingPlane(); lens.far_clip = sample.getFarClippingPlane();
    lens.focus_distance = sample.getFocusDistance(); lens.f_stop = sample.getFStop();
    // Shutter metadata never changes the artboard frame rate or enables blur/DOF.
    if (!valid_camera(lens)) throw std::runtime_error("Camera lens is outside supported ranges: " + node.path);
    node.cameras.push_back(value);
  }
}
struct Entry { Abc::IObject object; std::optional<std::size_t> parent; bool camera{}, included{}; };
void enumerate(Abc::IObject object, std::optional<std::size_t> parent, std::vector<Entry>& entries,
               Budget& budget, unsigned depth = 0) {
  if (depth > 256) throw std::runtime_error("Alembic hierarchy exceeds the depth budget");
  budget.check();
  for (std::size_t i = 0; i < object.getNumChildren(); ++i) {
    budget.check();
    if (++budget.paths > budget.limits.paths) throw std::runtime_error("Alembic hierarchy exceeds the path budget");
    const auto& header = object.getChildHeader(i);
    // Metadata only: no mesh, point, curve or arbitrary-property readers exist here.
    Abc::IObject child(object, header.getName());
    budget.check(sizeof(Entry) + child.getFullName().size());
    const auto index = entries.size();
    const bool camera = Geom::ICamera::matches(header);
    entries.push_back({child, parent, camera, camera});
    if (camera) for (auto p = parent; p; p = entries[*p].parent) entries[*p].included = true;
    enumerate(child, index, entries, budget, depth + 1);
  }
}
} // namespace

std::string fingerprint(const std::filesystem::path& path) {
  const auto size = std::filesystem::file_size(path);
  const auto modified = std::filesystem::last_write_time(path).time_since_epoch().count();
  std::ifstream stream(path, std::ios::binary);
  if (!stream) throw std::runtime_error("Cannot open Alembic source");
  std::array<char, 65536> buffer{};
  std::uint64_t hash = 14695981039346656037ull;
  // Bounded header + evenly spread content hash, independent of total geometry size.
  for (unsigned i = 0; i < 17; ++i) {
    const auto offset = size > buffer.size() ? (size - buffer.size()) / 16 * i : 0;
    stream.clear(); stream.seekg(static_cast<std::streamoff>(offset));
    const auto count = static_cast<std::streamsize>(std::min<std::uintmax_t>(size - offset, buffer.size()));
    stream.read(buffer.data(), count);
    if (stream.gcount() != count) throw std::runtime_error("Alembic source changed while fingerprinting");
    if (!i && (count < 5 || std::string_view(buffer.data(), 5) != "Ogawa"))
      throw std::runtime_error("Only Ogawa Alembic archives are supported (HDF5 is unavailable)");
    for (std::streamsize j = 0; j < count; ++j) { hash ^= static_cast<unsigned char>(buffer[j]); hash *= 1099511628211ull; }
    if (size <= buffer.size()) break;
  }
  std::ostringstream result;
  result << size << ':' << modified << ':' << std::hex << hash;
  return result.str();
}
std::shared_ptr<const core::AlembicSource> read_cameras(const std::filesystem::path& path,
                                                      std::stop_token stop, ReadLimits limits) {
  const auto before = fingerprint(path);
  auto result = std::make_shared<core::AlembicSource>();
  result->fingerprint = before;
  Budget budget{limits, stop};
  {
    const auto utf8 = path.u8string();
    // One reader stream; no mmap and no SDK handles survive this scope.
    Abc::IArchive archive(Alembic::AbcCoreOgawa::ReadArchive(1, false),
        std::string(utf8.begin(), utf8.end()), Abc::ErrorHandler::kThrowPolicy);
    std::vector<Entry> entries;
    enumerate(archive.getTop(), {}, entries, budget);
    std::vector<std::optional<std::size_t>> included(entries.size());
    bool any_camera = false, any_time = false;
    const auto include_time = [&](const auto& samples) {
      if (samples.empty()) return;
      for (std::size_t i = 1; i < samples.size(); ++i)
        if (!(samples[i].seconds > samples[i - 1].seconds)) throw std::runtime_error("Unordered Alembic sample times");
      // A static property's default time must not extend an animated archive's range.
      if (samples.size() < 2) return;
      if (!any_time) { result->start_seconds = samples.front().seconds; result->end_seconds = samples.back().seconds; any_time = true; }
      else { result->start_seconds = std::min(result->start_seconds, samples.front().seconds);
             result->end_seconds = std::max(result->end_seconds, samples.back().seconds); }
    };
    for (std::size_t i = 0; i < entries.size(); ++i) {
      auto& entry = entries[i];
      if (!entry.included) continue;
      budget.check(sizeof(core::AlembicSourceNode));
      included[i] = result->nodes.size();
      core::AlembicSourceNode node;
      node.path = entry.object.getFullName();
      if (entry.parent) node.parent = included[*entry.parent];
      if (Geom::IXform::matches(entry.object.getHeader())) {
        node.schema = core::AlembicSchema::xform; read_transform(entry.object, node, budget);
      }
      if (entry.camera) {
        node.schema = core::AlembicSchema::camera;
        read_camera(entry.object, node, budget); any_camera |= !node.cameras.empty();
      }
      if (auto visibility = Geom::GetVisibilityProperty(entry.object)) {
        for (std::size_t n = 0; n < visibility.getNumSamples(); ++n) {
          budget.check(sizeof(core::AlembicVisibilitySample), true);
          const int value = visibility.getValue(Abc::ISampleSelector(static_cast<Abc::index_t>(n)));
          if (value < -1 || value > 1) throw std::runtime_error("Invalid Alembic visibility: " + node.path);
          node.visibility.push_back({sample_time(visibility.getTimeSampling(), n), value});
        }
      }
      include_time(node.transforms); include_time(node.cameras); include_time(node.visibility);
      result->nodes.push_back(std::move(node));
    }
    if (!any_camera) throw std::runtime_error("The archive contains no supported perspective cameras");
  }
  budget.check();
  if (fingerprint(path) != before) throw std::runtime_error("Alembic source changed during extraction; retry after the writer finishes");
  result->bytes = budget.bytes;
  return result;
}
} // namespace vecto::alembic
