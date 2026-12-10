#pragma once
#include "inspector_row_factory.hpp"
#include "swatch_chip_grid.hpp"
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <map>
#include <memory>
class QScrollArea;
class QToolButton;
class QVBoxLayout;
namespace vecto::ui::windows {
// Composes existing resource chips and inspector rows; owns no document state.
class MaterialThumbnailStore;
class MaterialObjectThumbnails;
class MaterialControls final {
 public:
  MaterialControls(core::EditorServices&, QWidget* parent, std::function<void()> changed,
                   std::function<void()> preview, std::function<void(QString)> failed);
  ~MaterialControls();
  QWidget* panel() const;
  QWidget* basic() const;
  QWidget* surface() const;
  bool active() const noexcept { return !selected_.empty(); }
  void refresh();
  void clear_selection();
  int thumbnail_cache_bytes() const;
 private:
  void thumbnail_idle();
  void select(const core::Uuid&, Qt::KeyboardModifiers);
   void context(const core::Uuid&, QPoint);
   void report(const core::ActionResult&);
  // The icon rail above the chips: New, Duplicate, Rename, Select Users, Delete.
  QWidget* create_rail(QWidget* parent);
  void sync_rail();
  void open_graph(const core::Uuid&);
  struct Rail {
    QPointer<QToolButton> apply, duplicate, rename, select_users, remove;
  } rail_;
  // Double-click: the Node Graph opens the Material's graph and Attributes shows a document
  // Material; the object selection stays.
  void inspect(const core::Uuid&);
  // Picked document Materials (not Material objects), what the rail acts on.
  std::vector<core::Uuid> picked_surfaces() const;
  // Apply puts a Material on the selected objects (not Material objects).
  std::vector<core::Uuid> apply_targets() const;
  void apply(const core::Uuid& material);
  // Single click: the picked Materials (chip highlight). selected_ is what Attributes shows.
  std::vector<core::Uuid> picked_;
  QPointer<QWidget> root_;
  std::optional<core::PropertyValue> default_value(std::string_view) const;
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  std::vector<core::Uuid> selected_;
  core::SelectionState object_selection_;
  std::uint64_t session_{}, material_selection_generation_{};
  QPointer<QScrollArea> panel_, basic_, surface_;
  QVBoxLayout* list_{};
  std::unique_ptr<MaterialThumbnailStore> thumbnails_;
  std::unique_ptr<MaterialObjectThumbnails> procedural_thumbnails_;
  bool list_view_{};
  QFormLayout *basic_form_{}, *surface_form_{};
  std::vector<core::Uuid> groups_;
  std::vector<SwatchChipGrid*> grids_;
  InspectorRefresh refresh_;
  EditGesture gesture_;
  InspectorRowFactory rows_;
  // Material graphs (shader-graph.md 10.2): the Surface Output's rows, rebuilt when the
  // selection or which inputs are connected changes.
  bool refresh_graph_surface();
  QWidget* surface_texture_button(std::string_view input,std::string_view label);
  std::vector<std::string> graph_structure_;
  std::vector<QPointer<QWidget>> graph_rows_;
  // Surface section folds chosen here, kept while a connection change rebuilds the rows.
  std::map<QString,bool> surface_folds_;
};
}
