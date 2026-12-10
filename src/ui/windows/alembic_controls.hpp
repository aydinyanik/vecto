#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/references.hpp"
#include <QtCore/QFileSystemWatcher>
#include <QtWidgets/QScrollArea>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>

class QLabel;
class QPushButton;
namespace vecto::ui::windows {
class ReferencePathField;
class AlembicControls final : public QScrollArea {
 public:
  AlembicControls(core::EditorServices&, std::function<void(bool)> changed,
                  std::function<void(QString)> error, QWidget* parent = nullptr);
  ~AlembicControls() override;
  void place(core::CreationMode);
  void refresh();
  void reload_sources();
  std::function<void(std::vector<core::ReferencePathEdit>, QString)> batch_relink;
 private:
  struct Request {
    core::Uuid document, reference;
    std::uint64_t revision{};
    std::vector<core::Uuid> selection;
    core::AlembicReferenceIntent intent;
    core::CreationMode mode{core::CreationMode::normal};
    bool restore{};
  };
  struct Result { Request request; std::shared_ptr<const core::AlembicSource> source; std::string error; };
  std::optional<core::Uuid> selected_reference() const;
  std::vector<core::Uuid> selected_references() const;
  void start(Request);
  void poll();
  void update_source(bool relink);
  void watch_sources();
  void source_changed(const QString&);
  core::EditorServices& editor_;
  std::function<void(bool)> changed_;
  std::function<void(QString)> error_;
  ReferencePathField* path_{};
  QLabel *status_{}, *details_{}, *camera_title_{};
  QPushButton *reload_{}, *relink_{}, *cancel_{}, *activate_{};
  bool busy_{};
  core::Uuid document_id_;
  QFileSystemWatcher watcher_;
  std::uint64_t watch_revision_{~std::uint64_t{0}};
  std::unordered_map<std::string, std::string> attempted_, messages_;
  std::unordered_map<std::string, std::weak_ptr<const core::AlembicSource>> sources_;
  std::mutex mutex_;
  std::optional<Result> result_;
  std::jthread worker_;
};
} // namespace vecto::ui::windows
