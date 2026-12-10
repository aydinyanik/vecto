#pragma once
#include <QtWidgets/QWidget>
#include <cstdint>
#include <functional>

class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {
// The Cache group's commands on the System Render tab (particles-3d.md 7.7): the first selected
// System's cache state, Bake Cache, Clear Cache, Export Alembic and Cancel, acting on every
// selected 3D Particle System. Background progress refreshes it without document edits.
class ParticleCacheStrip final : public QWidget {
 public:
  ParticleCacheStrip(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                     QWidget* parent = nullptr);
  void refresh();

 private:
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLabel* status_{};
  QProgressBar* progress_{};
  QPushButton *bake_{}, *clear_{}, *export_{}, *cancel_{};
  QTimer* poll_{};
  std::uint64_t shown_generation_{}, shown_revision_{};
};
}  // namespace vecto::ui::windows
