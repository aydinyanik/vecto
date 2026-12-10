// Installs Alembic point output for 3D particle disk cache exports (particles-3d.md 7.7) in builds
// that link Alembic; the widgets library that runs the export jobs does not link it.
#include "../windows/particle_cache_jobs.hpp"
#ifdef VECTO_ALEMBIC
#include "vecto/alembic/points_writer.hpp"

namespace vecto_desktop {
namespace {
using vecto::ui::windows::ParticlePointsSink;
class AlembicPoints final : public ParticlePointsSink {
 public:
  AlembicPoints(const std::filesystem::path& path, std::string_view name, const vecto::core::Particle3DCacheLayout& layout)
      : writer_(path, name, layout) {}
  void add(const vecto::core::Particle3DCacheFrame& frame) override { writer_.add(frame); }
  void finish() override { writer_.finish(); }

 private:
  vecto::alembic::ParticlePointsWriter writer_;
};
std::unique_ptr<ParticlePointsSink> make_points(const std::filesystem::path& path, std::string_view name,
                                                const vecto::core::Particle3DCacheLayout& layout) {
  return std::make_unique<AlembicPoints>(path, name, layout);
}
[[maybe_unused]] const bool installed = [] {
  vecto::ui::windows::set_particle_points_factory(&make_points);
  return true;
}();
}  // namespace
}  // namespace vecto_desktop
#endif
