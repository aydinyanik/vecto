#pragma once

#include "asset_tag_model.hpp"
#include "vecto/application/asset_library.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <atomic>
#include <future>
#include <mutex>

class QCheckBox;
class QDialog;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
class QWidget;

namespace vecto::ui::windows {
class ProgressDialog;
class AssetTagController final : public QObject {
 public:
  using Catalog = std::function<const std::vector<application::LibraryAsset>&()>;
  using Selection = std::function<std::vector<application::LibraryAsset>()>;
  using Edit = std::function<void(std::function<QString(const application::AssetLibrary&, std::stop_token)>)>;
  AssetTagController(application::AssetLibrary, QWidget*, Catalog, Selection,
      std::function<bool()> busy, std::function<void(const application::LibraryAsset&)> changed,
      Edit, QString storage = {});
  ~AssetTagController() override;
  void show_manager();
  void tag_selection();
  void set_document_busy(std::function<bool()>);
  void catalog_changed();
  void set_enabled(bool);
  void download(bool builtin = true);
  void use_model(const QString& directory);
  void cancel();
 protected:
  bool eventFilter(QObject*, QEvent*) override;
 private:
  struct Loaded { AssetTagModel model; std::shared_ptr<application::ImageTagger> engine; };
  struct Task {
    std::stop_source stop;
    std::atomic_bool cancelled{};
    std::mutex mutex;
    QString phase;
    std::uint64_t done{};
    std::optional<std::uint64_t> total;
  };
  struct Result {
    QString kind, directory, stamp, error;
    std::string asset;
    std::shared_ptr<Loaded> loaded;
    std::optional<application::AssetTagging> tagging;
  };
  struct BatchJob {
    std::size_t index{};
    std::shared_ptr<Task> task;
    std::future<Result> future;
  };
  struct Batch {
    std::vector<application::LibraryAsset> assets;
    std::vector<QString> errors;
    std::size_t next{};
    std::size_t completed{};
    bool loading{};
    std::vector<BatchJob> jobs;
    std::vector<std::size_t> retry;
  };
  void submit(std::function<Result(const std::shared_ptr<Task>&)>);
  void pump();
  void finish(Result);
  void infer(application::LibraryAsset);
  static Result analyse(const application::LibraryAsset&, const std::shared_ptr<Loaded>&, const std::shared_ptr<Task>&);
  void publish(Result&);
  void refresh_dialog();
  void pump_batch();
  void finish_batch_asset(std::size_t index, Result);
  void cancel_batch();
  void show_review(std::vector<application::LibraryAsset>, std::vector<QString>);
  void refresh_review_theme();
  void remove_downloads();
  void save_preferences();
  bool busy() const;
  application::AssetLibrary library_;
  QWidget* owner_{};
  Catalog catalog_;
  Selection selection_;
  std::function<bool()> busy_, document_busy_;
  std::function<void(const application::LibraryAsset&)> changed_;
  Edit edit_;
  QString storage_, preference_, custom_, pending_model_, message_;
  bool enabled_{}, want_load_{};
  std::size_t cursor_{};
  QElapsedTimer activity_, cycle_;
  QTimer* timer_{};
  std::shared_ptr<Loaded> loaded_;
  std::shared_ptr<Task> task_;
  std::future<Result> future_;
  QPointer<QDialog> dialog_;
  QPointer<QDialog> review_dialog_;
  QPointer<ProgressDialog> batch_progress_;
  std::optional<Batch> batch_;
  std::vector<BatchJob> retiring_;
  QCheckBox* enabled_control_{};
  QLabel* status_{};
  QProgressBar* progress_{};
  QPushButton* builtin_button_{};
  QPushButton* runtime_button_{};
  QPushButton* custom_button_{};
  QPushButton* use_builtin_{};
  QPushButton* remove_{};
  QPushButton* cancel_{};
};
}  // namespace vecto::ui::windows
