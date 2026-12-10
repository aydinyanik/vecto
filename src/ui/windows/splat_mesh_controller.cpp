#include "splat_mesh_controller.hpp"
#include "image_link_job.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/splat_point_commands.hpp"
#include <QtCore/QTimer>
#include <filesystem>
#include <optional>
#include <utility>
namespace vecto::ui::windows {
// The written mesh of a finished job, on its way into the document.
struct SplatMeshController::MeshLink final {
  ImageLinkJob job;
  std::filesystem::path file;            // the mesh being read (empty: none)
  std::optional<ImageJobResult> result;  // read, waiting for an open edit to end

  // Whether the mesh state changed (the mesh was placed or failed).
  bool poll(core::EditorServices& editor) {
    const auto wanted = editor.splat_points.mesh_file();
    if (!wanted || *wanted != file) {
      // Stopped, discarded or replaced: a read in flight belongs to nothing any more.
      if (!file.empty()) {
        job.cancel();
        file.clear();
        result.reset();
      }
      if (!wanted) return false;
      file = *wanted;
      core::ImageIntent request;
      request.locator = core::reference_utf8_path(std::filesystem::absolute(file).lexically_normal());
      request.name = "Mesh";
      job.start({std::move(request)}, true);
      return false;
    }
    if (!result) result = job.take();
    if (!result) return false;

    if (result->cancelled || !result->error.empty() || result->images.size() != 1) {
      editor.splat_points.fail_mesh(result->error.empty() ? "the written mesh could not be read" : result->error);
      file.clear();
      result.reset();
      return true;
    }
    const auto& prepared = result->images.front();
    const auto placed = editor.splat_points.place_mesh(prepared.intent, prepared.pixels);
    // An open edit: the mesh keeps waiting and is placed on a later tick.
    if (!placed.ok && editor.splat_points.mesh_file() == wanted) return false;
    file.clear();
    result.reset();
    return true;
  }
};

SplatMeshController::~SplatMeshController() = default;

SplatMeshController::SplatMeshController(core::EditorServices& editor, std::function<void()> changed, QObject* parent)
    : QObject(parent), link_(std::make_unique<MeshLink>()) {
  auto* timer = new QTimer(this);
  timer->setObjectName("splatMeshPollTimer");
  timer->setInterval(100);
  connect(timer, &QTimer::timeout, this, [this, &editor, changed = std::move(changed)] {
    bool updated = editor.splat_points.poll();
    if (link_->poll(editor)) updated = true;
    if (updated && changed) changed();
  });
  timer->start();
}
}
