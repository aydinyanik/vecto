#pragma once

#include <QtCore/QFileInfo>
#include <QtCore/QModelIndex>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtWidgets/QWidget>

#include <stop_token>
#include <thread>
#include <vector>

class QAbstractFileIconProvider;
class QLabel;
class QStandardItemModel;
class QTreeView;

namespace vecto::ui::windows {

// Flat list of the files and folders below a root folder whose names contain a
// search text. The tree is walked breadth-first on a worker thread, so the
// nearest matches arrive first and the dialog stays responsive in large trees.
class FileSearchResults final : public QWidget {
 public:
  struct Query {
    QString root;
    QString needle;
    QStringList patterns;  // File name wildcards; empty accepts every file.
    bool folders_only = false;
  };

  FileSearchResults(const QAbstractFileIconProvider* icons, QWidget* parent);
  ~FileSearchResults() override;

  // Cancels any running walk and starts a new one with an empty list.
  void search(Query query);
  // Cancels the running walk and waits for the worker to finish.
  void stop();

  QTreeView* view() const { return view_; }
  QString path(const QModelIndex& index) const;
  bool is_dir(const QModelIndex& index) const;

 private:
  void walk(std::stop_token stop, Query query, int generation);
  void post(int generation, std::vector<QFileInfo>& entries, bool done, bool truncated);
  void receive(int generation, const std::vector<QFileInfo>& entries, bool done, bool truncated);
  void update_status(bool searching, bool truncated);

  const QAbstractFileIconProvider* icons_;
  QStandardItemModel* model_ = nullptr;
  QTreeView* view_ = nullptr;
  QLabel* status_ = nullptr;
  QString root_;
  int generation_ = 0;
  int found_ = 0;
  std::jthread worker_;
};

}  // namespace vecto::ui::windows
