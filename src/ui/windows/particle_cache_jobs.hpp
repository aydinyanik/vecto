#pragma once
#include "vecto/core/particles_3d_cache.hpp"
#include <QtCore/QString>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {
// What the inspector and the automation bridge show of one System's disk cache.
struct ParticleCacheSummary final {
  bool baked{};                // A cache file exists for the System.
  std::size_t frames{};        // Baked frames, from `first` to `last`.
  std::int64_t first{}, last{};
  std::uint64_t bytes{};
  std::uint32_t slot_count{};  // Most particle slots in one baked frame.
  bool running{};              // A bake or export of this System is queued or running.
  bool exporting{};            // ... and it writes an Alembic file.
  std::size_t done{}, total{};
  QString message;             // Last stop reason or failure; empty while it went fine.
  QString path;                // Where the cache is (or the next bake writes it). UTF-8 path.
};

// Alembic point output (vecto::alembic::ParticlePointsWriter), installed by builds that link
// Alembic: the widgets library does not.
class ParticlePointsSink {
 public:
  virtual ~ParticlePointsSink() = default;
  virtual void add(const core::Particle3DCacheFrame&) = 0;
  virtual void finish() = 0;
};
using ParticlePointsFactory = std::unique_ptr<ParticlePointsSink> (*)(const std::filesystem::path&, std::string_view name,
                                                                     const core::Particle3DCacheLayout&);
void set_particle_points_factory(ParticlePointsFactory) noexcept;
[[nodiscard]] bool particle_points_export_available() noexcept;

// 3D particle disk cache jobs (particles-3d.md 7.7): Bake Cache simulates a System over its
// artboard's playback range with the Output pipeline on one background thread and its own GPU
// context, and writes the cache file; Export Alembic writes the baked cache (baking it first
// when there is none) as Alembic points. The canvas never waits on them. A finished bake turns
// Use Cache on (one undoable step) and re-evaluates the System.
class ParticleCacheJobs final {
 public:
  static ParticleCacheJobs& instance();
  ParticleCacheJobs(const ParticleCacheJobs&) = delete;
  ParticleCacheJobs& operator=(const ParticleCacheJobs&) = delete;
  // UI thread. Each returns an error message, or empty when the job was queued.
  QString bake(core::EditorServices&, const core::Uuid& system);
  QString export_alembic(core::EditorServices&, const core::Uuid& system, const std::filesystem::path& file);
  void cancel(const core::Uuid& system);
  // Removes the System's cache file (not undoable) after cancelling its job; Use Cache stays as
  // it is, so the System simulates live until it is baked again.
  QString clear(core::EditorServices&, const core::Uuid& system);
  [[nodiscard]] ParticleCacheSummary summary(const core::EditorServices&, const core::Uuid& system);
  // Advances on progress, completion and clears, for refreshing displays.
  [[nodiscard]] std::uint64_t generation() const;

 private:
  ParticleCacheJobs();
  ~ParticleCacheJobs();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::ui::windows
