#pragma once
#include <QtCore/QObject>
#include <functional>
#include <memory>
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
// Exactly one owner per desktop/editor, independent of inspector lifetime: advances the Point
// Cloud > Mesh job (gaussian-splats.md section 12) and, when its mesh file is written, reads it
// on the image link job's worker (the Place path's glTF import) and hands it back to the
// commands for the one "Mesh Points" undo step.
class SplatMeshController final : public QObject {
 public:
  SplatMeshController(core::EditorServices&, std::function<void()> changed, QObject* parent = nullptr);
  ~SplatMeshController() override;

 private:
  struct MeshLink;
  std::unique_ptr<MeshLink> link_;
};
}
