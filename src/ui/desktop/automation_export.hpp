#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-017 delivery jobs (docs/slices/API-017-output.md): `export` plans and captures on the editor thread;
// the desktop's output pipeline (run_output_batch, or Lottie analysis + publication) runs on a dedicated
// output thread. One job runs at a time; finished jobs are retained for 600 s, at most 8 in all.
class ExportJobs final {
 public:
  explicit ExportJobs(vecto::core::EditorServices&);
  ~ExportJobs();
  ExportJobs(const ExportJobs&) = delete;
  ExportJobs& operator=(const ExportJobs&) = delete;
  [[nodiscard]] QJsonObject submit(const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
// GAME-004, GAME-045: `character_edit` with kind "game_character": edits the Game Export settings of a
// defined character (`settings`: the fields to change). One undo step; never keyed.
[[nodiscard]] QJsonObject game_character_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
