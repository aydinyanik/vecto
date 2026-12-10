#pragma once

#include "asset_drag_drop.hpp"
#include "vecto/application/asset_palette.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <unordered_map>

class QComboBox;
class QFileSystemWatcher;
class QLineEdit;
class QLabel;
class QListView;
class QScrollArea;
class QHBoxLayout;
class QSlider;
class QSortFilterProxyModel;
class QStandardItemModel;
class QToolButton;
class QVBoxLayout;

namespace vecto::core { class Editor; }
namespace vecto::ui::windows {
// The Assets panel's library: $VECTO_ASSET_LIBRARY_PATH, else <AppDataLocation>/asset-library.
[[nodiscard]] std::filesystem::path asset_library_directory();
class FileThumbnails;
class AssetFacetButton;
class NativeAssetController;
class AssetTagController;

class AssetsPanel final : public QWidget {
 public:
  using Place = AssetPlacement;
  using Capture = std::function<core::Document()>;
  using StatusMessage = std::function<void(const QString&)>;
  explicit AssetsPanel(Place place, QWidget* parent = nullptr, std::filesystem::path directory = {},
      Capture capture = {}, StatusMessage status_message = {});
  ~AssetsPanel() override;
  void import_files(const QStringList& files);
  void refresh();
  void add_folder(const QString& path);
  // Libraries that accept saved selections: the main library and active watched libraries.
  [[nodiscard]] std::vector<std::pair<QString, std::filesystem::path>> writable_libraries() const;
  void save_template(const QString& name);
  void import_library(const QString& file);
  void export_library(const QString& file, bool selection_only = true);
  // `open_copy` opens a file as a new untitled project and returns an error message (Edit Asset).
  void bind_native_assets(core::Editor&, std::function<void()> changed, std::function<QString(const QString&)> open_copy = {});
  // Saves the active project back to the library asset it was opened from by Edit Asset;
  // false when it is an ordinary project.
  bool update_edited_asset();
  void save_selection();
  // Pose library (rigging Stage 11b): saves a Poses tag's pose; pose assets (tagged
  // Pose) apply to the selection when placed or dropped.
  void save_pose(const core::Uuid& tag, const core::Uuid& pose);
  [[nodiscard]] static bool pose_asset(const application::LibraryAsset&);
  // Drawing assets (Stage 12c): drawings, cycles and mouth sets saved from a Drawing Layer.
  [[nodiscard]] static bool drawings_asset(const application::LibraryAsset&);
  // Character templates (retargeting R1): template-only assets tagged Character Template; placing
  // one adds its template to the document.
  void save_character_template(const core::Uuid& id);
  [[nodiscard]] static bool character_template_asset(const application::LibraryAsset&);
  void save_drawings(const core::Uuid& layer, std::optional<std::pair<std::int32_t, std::int32_t>> range);
  // Searchable picker of drawing assets for the selected Drawing Layer, with Repeat and Linked.
  void pick_drawings(QWidget* parent);
  void insert_native(const application::LibraryAsset&, core::CreationMode);
  void set_thumbnail_side(int side);
  [[nodiscard]] int thumbnail_side() const { return thumbnail_side_; }

 protected:
  void showEvent(QShowEvent*) override;
  void dragEnterEvent(QDragEnterEvent*) override;
  void dropEvent(QDropEvent*) override;
  bool eventFilter(QObject*, QEvent*) override;

 private:
  struct Result {
    std::vector<application::LibraryAsset> assets;
    std::vector<application::AssetFolder> folders;
    std::vector<application::AssetPack> packs;
    std::vector<application::AssetPackRelease> pack_catalog;
    QString message;
  };
  struct FolderProgress {
    std::mutex mutex;
    std::vector<application::LibraryAsset> pending;
    std::vector<std::filesystem::path> paths;
  };
  struct PackControls;
  struct ArtworkControls;
  NativeAssetController* native_{};
  std::function<QString(const QString&)> open_copy_;
  AssetTagController* tagging_{};
  struct PackProgress {
    std::mutex mutex;
    QString phase;
    std::uint64_t completed{};
    std::optional<std::uint64_t> total;
  };
  enum class PackOperation { refresh, install, install_all, remove };
  void start(std::function<QString(const application::AssetLibrary&, std::stop_token)> operation);
  void poll();
  void update_actions();
  void place_selected();
  void rename_selected();
  void remove_selected();
  void organize_selected();
  void favorite_selected();
  void request_template();
  void update_filters();
  void initialize_filters(QVBoxLayout*);
  void initialize_results(QVBoxLayout*);
  void refresh_facets();
  void clear_filters();
  void update_filter_summary();
  void initialize_artwork(QVBoxLayout*);
  void initialize_tagging(QHBoxLayout*);
  void manage_tagging();
  void update_artwork();
  void request_artwork(int row);
  void pump_artwork();
  void open_preview();
  void show_details();
  void add_color_filter(core::Color);
  void clear_color_filters();
  void append_color_chips();
  [[nodiscard]] application::AssetColorFilter color_filter() const;
  [[nodiscard]] std::vector<application::LibraryAsset> selected_assets() const;
  void refresh_collections();
  void initialize_folders(QVBoxLayout*);
  void folder_menu();
  void create_library();
  void edit_selected_asset();
  void request_library_import();
  void request_library_export(bool selection_only);
  void scan_folders(const QString& id = {}, bool explicit_rescan = false,
      const QString& add_path = {});
  void queue_folder_scan();
  void refresh_sources();
  void update_watches(const std::vector<std::filesystem::path>&);
  void upsert_asset(const application::LibraryAsset&);
  void manage_packs();
  void update_pack_dialog();
  void run_pack_operation(PackOperation);
  void report_status(const QString& message);
  const application::LibraryAsset* selected() const;

  application::AssetLibrary library_;
  Place place_;
  Capture capture_;
  StatusMessage status_message_;
  std::vector<application::LibraryAsset> assets_;
  std::vector<application::AssetFolder> folders_;
  std::vector<application::AssetPack> packs_;
  std::vector<application::AssetPackRelease> pack_catalog_;
  std::unordered_map<std::string, int> asset_rows_;
  QStandardItemModel* model_{};
  QSortFilterProxyModel* filter_{};
  QListView* list_{};
  QLineEdit* search_{};
  QComboBox *collection_{}, *sort_{};
  AssetFacetButton *source_{}, *kind_{}, *category_{}, *tags_{};
  QLabel *result_count_{}, *empty_results_{};
  QToolButton* clear_filters_{};
  QScrollArea* active_filters_{};
  QHBoxLayout* filter_chips_{};
  AssetFacetButton* variant_{};
  QComboBox* icon_style_{};
  QSlider* size_{};
  int thumbnail_side_{96};
  QToolButton *import_{}, *place_button_{}, *rename_{}, *remove_{}, *reload_{};
  QToolButton *save_{}, *organize_{}, *favorite_{}, *favorites_only_{};
  QToolButton *add_folder_{}, *folder_options_{}, *manage_packs_{};
  std::shared_ptr<PackControls> pack_controls_;
  std::shared_ptr<PackProgress> pack_progress_;
  QString pack_message_;
  bool pack_active_{};
  bool exchange_active_{};
  QFileSystemWatcher* watcher_{};
  QTimer folder_debounce_, folder_poll_;
  QTimer search_debounce_;  // Typed search text refilters once typing pauses.
  std::shared_ptr<FolderProgress> folder_progress_;
  bool indexing_{}, scan_queued_{};
  FileThumbnails* thumbnails_{};
  std::shared_ptr<ArtworkControls> artwork_;
  QTimer timer_;
  std::stop_source stop_;
  std::future<Result> work_;
  // A user request that arrived while background work (a watcher refresh, say) was running;
  // it starts once that work finishes instead of being dropped.
  std::function<QString(const application::AssetLibrary&, std::stop_token)> queued_operation_;
};
}  // namespace vecto::ui::windows
