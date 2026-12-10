#include "vecto/alembic/points_writer.hpp"
#include <Alembic/AbcCoreOgawa/All.h>
#include <Alembic/AbcGeom/All.h>
#include <bit>
#include <cctype>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace vecto::alembic {
namespace {
namespace Abc = Alembic::Abc;
namespace Geom = Alembic::AbcGeom;
namespace fs = std::filesystem;
// Vecto document pixels (96 per inch, Y down, +Z away from the camera) to Alembic Y-up
// centimetres, the inverse of the linked-camera import (alembic_sampling.cpp).
constexpr double kCentimetres = 2.54 / 96;
// State channels (particles_3d_state.hpp): position, velocity, birth, life, ID low/high, flags.
enum Channel : std::size_t { px, py, pz, vx, vy, vz, birth, life, id_low, id_high, flags };
float word(const core::Particle3DCacheFrame& frame, std::size_t channel, std::size_t slot) {
  return std::bit_cast<float>(frame.words[channel * frame.slot_count + slot]);
}
Imath::V3f to_alembic(double x, double y, double z) {
  return {float(x * kCentimetres), float(-y * kCentimetres), float(-z * kCentimetres)};
}
std::string object_name(std::string_view name) {
  std::string result;
  for (const char c : name) result.push_back(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' ? c : '_');
  return result.empty() ? std::string("particles") : result;
}
} // namespace

struct ParticlePointsWriter::Impl final {
  fs::path path, part;
  core::Particle3DCacheLayout layout;
  std::optional<Abc::OArchive> archive;
  std::optional<Geom::OXform> xform;
  std::optional<Geom::OPoints> points;
  std::optional<Geom::OFloatGeomParam> age, life;
  bool finished{};
};

ParticlePointsWriter::ParticlePointsWriter(fs::path path, std::string_view name, const core::Particle3DCacheLayout& layout)
    : impl_(std::make_unique<Impl>()) {
  if (layout.state_words < 11 || !(layout.fps > 0)) throw std::runtime_error("The particle cache cannot be exported");
  impl_->path = std::move(path);
  impl_->part = impl_->path;
  impl_->part += ".part";
  impl_->layout = layout;
  try {
    impl_->archive.emplace(Alembic::AbcCoreOgawa::WriteArchive(), impl_->part.string(), Abc::MetaData(),
                           Abc::ErrorHandler::kThrowPolicy);
    const Abc::TimeSampling sampling(1.0 / layout.fps, double(layout.first_frame) / layout.fps);
    const auto index = impl_->archive->addTimeSampling(sampling);
    const auto label = object_name(name);
    impl_->xform.emplace(impl_->archive->getTop(), label, index);
    Geom::XformSample identity;
    impl_->xform->getSchema().set(identity);
    impl_->points.emplace(*impl_->xform, label + "Shape", index);
    auto parameters = impl_->points->getSchema().getArbGeomParams();
    impl_->age.emplace(parameters, "age", false, Geom::kVaryingScope, 1, index);
    impl_->life.emplace(parameters, "life", false, Geom::kVaryingScope, 1, index);
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string("Cannot write the Alembic file: ") + error.what());
  }
}

ParticlePointsWriter::~ParticlePointsWriter() {
  if (impl_->finished) return;
  try {
    impl_->age.reset();
    impl_->life.reset();
    impl_->points.reset();
    impl_->xform.reset();
    impl_->archive.reset();
  } catch (...) {
  }
  std::error_code error;
  fs::remove(impl_->part, error);
}

void ParticlePointsWriter::add(const core::Particle3DCacheFrame& frame) {
  const auto rows = std::size_t(impl_->layout.state_words) + impl_->layout.trail_words;
  if (frame.words.size() != rows * frame.slot_count) throw std::runtime_error("The particle cache record has the wrong size");
  std::vector<Imath::V3f> positions, velocities;
  std::vector<std::uint64_t> ids;
  std::vector<float> ages, lives;
  for (std::size_t slot = 0; slot < frame.slot_count; ++slot) {
    const auto state = frame.words[flags * frame.slot_count + slot];
    const double age = frame.seconds - word(frame, birth, slot), lifespan = word(frame, life, slot);
    if ((state & 2U) == 0 || age < 0 || age >= lifespan) continue;
    const auto& m = ((state & 1U) != 0 ? frame.world_from_local : frame.world_from_world).m;
    const double x = word(frame, px, slot), y = word(frame, py, slot), z = word(frame, pz, slot);
    const double u = word(frame, vx, slot), v = word(frame, vy, slot), w = word(frame, vz, slot);
    positions.push_back(to_alembic(m[0] * x + m[1] * y + m[2] * z + m[3], m[4] * x + m[5] * y + m[6] * z + m[7],
                                   m[8] * x + m[9] * y + m[10] * z + m[11]));
    velocities.push_back(to_alembic(m[0] * u + m[1] * v + m[2] * w, m[4] * u + m[5] * v + m[6] * w,
                                    m[8] * u + m[9] * v + m[10] * w));
    ids.push_back(std::uint64_t(frame.words[id_low * frame.slot_count + slot]) |
                  std::uint64_t(frame.words[id_high * frame.slot_count + slot]) << 32);
    ages.push_back(float(age));
    lives.push_back(float(lifespan));
  }
  try {
    const Abc::P3fArraySample position_sample(positions);
    const Abc::UInt64ArraySample id_sample(ids);
    const Abc::V3fArraySample velocity_sample(velocities);
    const Geom::OPointsSchema::Sample sample(position_sample, id_sample, velocity_sample);
    impl_->points->getSchema().set(sample);
    impl_->age->set(Geom::OFloatGeomParam::Sample(Abc::FloatArraySample(ages), Geom::kVaryingScope));
    impl_->life->set(Geom::OFloatGeomParam::Sample(Abc::FloatArraySample(lives), Geom::kVaryingScope));
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string("Writing the Alembic file failed: ") + error.what());
  }
}

void ParticlePointsWriter::finish() {
  try {
    impl_->age.reset();
    impl_->life.reset();
    impl_->points.reset();
    impl_->xform.reset();
    impl_->archive.reset();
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
} // namespace vecto::alembic
