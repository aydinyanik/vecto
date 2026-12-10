#pragma once
#include "native_asset_resources.hpp"
#include "vecto/core/editor.hpp"
#include <QtCore/QObject>
#include <QtCore/QString>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
class QTimer;
class QWidget;

namespace vecto::ui::windows {
class ProgressDialog;
class NativeAssetController final : public QObject {
 public:
  // Display name and folder of each library the Save dialog may write to.
  using Libraries = std::function<std::vector<std::pair<QString, std::filesystem::path>>()>;
  NativeAssetController(core::Editor&, Libraries libraries, QWidget* parent,
      std::function<void(QString)> status, std::function<void(std::filesystem::path)> changed);
  ~NativeAssetController() override;
  void save_selection();
  // Saves one pose of a Poses tag (rigging Stage 11b): the posed rig, tagged Pose in the
  // Poses category, holding only that pose.
  void save_pose(const core::Uuid& tag, const core::Uuid& pose);
  // Saves a Drawing Layer's drawings exposed in `range` (all without one) with that timing
  // as a cycle (Stage 12c), tagged Drawings (and Mouth Set when it has a mouth chart).
  void save_drawings(const core::Uuid& layer, std::optional<std::pair<std::int32_t, std::int32_t>> range);
  void insert(const application::LibraryAsset&, core::CreationMode);
  // Inserts a Drawings asset into the selected Drawing Layer
  // (DrawingLayerCommands::insert_library_drawings).
  void insert_drawings(const application::LibraryAsset&, std::int32_t repeat, bool linked);
  // Applies a pose asset to the selection (DrawingLayerCommands::apply_library_pose).
  void apply_pose(const application::LibraryAsset&, bool mirrored);
  // Saves a document's character template (retargeting R1, native_asset_templates.cpp) as a
  // template-only asset without objects, tagged Character Template in the Characters category.
  void save_character_template(const core::Uuid& id);
  // Adds a Character Template asset's template to the document (one undo step); with a part
  // of a defined character selected, its suggestion appears in the Character section.
  void add_character_template(const application::LibraryAsset&);
  // Edit Asset: opens a saved selection as a new project through `open` (which returns an error
  // message) and remembers it, so saving that project updates the library asset in place.
  void edit(const application::LibraryAsset&, const std::function<QString(const QString&)>& open);
  // Saves the active project back to the asset it was opened from by edit(). False when the
  // active project is not an edited asset, so the caller saves it normally.
  bool update_edited();
  [[nodiscard]] bool busy() const noexcept { return busy_; }
  // Whether one Drawing Layer is selected to receive drawing assets.
  [[nodiscard]] bool drawing_layer_selected() const { return editor_.drawing_layers.selected_drawing_layers().size() == 1; }
 private:
  struct Result {
    application::PreparedLibraryAsset prepared;
    application::NativeAsset asset;
    ImageLinkJob::Cache pixels;
    std::filesystem::path resources, library;
    QString error;
  };
  void begin(const QString&);
  void finish();
  static void remove_owned_resources(const std::filesystem::path&);
  core::Editor& editor_;
  Libraries libraries_;
  QWidget* widget_{};
  std::function<void(QString)> status_;
  std::function<void(std::filesystem::path)> changed_;
  ProgressDialog* progress_{};
  QTimer* timer_{};
  std::jthread worker_;
  std::mutex mutex_;
  std::optional<Result> result_;
  std::uint64_t session_{};
  core::Uuid document_;
  core::Document destination_;
  std::vector<core::Uuid> selection_;
  core::Uuid artboard_;
  core::CreationMode mode_{core::CreationMode::normal};
  QString name_;
  bool busy_{}, saving_{}, cancelled_{};
  std::optional<bool> applying_pose_;  // mirrored when true
  std::int32_t pose_frame_{};          // the frame the pose was requested at
  bool adding_template_{};
  [[nodiscard]] core::ActionResult apply_character_template(const application::NativeAsset&);
  struct DrawingInsert { std::string asset; std::int32_t repeat{1}; bool linked{true}; };
  std::optional<DrawingInsert> inserting_drawings_;
  struct DrawingSave { core::Uuid layer; std::optional<std::pair<std::int32_t, std::int32_t>> range; };
  void save(std::optional<std::pair<core::Uuid, core::Uuid>> pose, std::optional<DrawingSave> drawings = std::nullopt);
  struct AssetEdit { std::filesystem::path contents; std::string name; application::NativeAssetInfo info; };
  std::unordered_map<std::string, AssetEdit> edits_;  // by document id
  struct AssetUpdate { core::ProjectSaveSnapshot snapshot; };
  std::optional<AssetUpdate> updating_;
};
}  // namespace vecto::ui::windows
