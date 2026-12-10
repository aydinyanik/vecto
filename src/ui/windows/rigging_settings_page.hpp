#pragma once
// Settings ▸ Rigging (retargeting R1; plan section 10.6, item 4): the per-user Name
// Synonyms list that Suggest Chains reads (rig_synonym_settings.hpp). Words that mean
// one part, the chain they make, sorting qualifiers and ignored rig suffixes; export and
// import share one list across a team. Suggestions only: documents never depend on it.
#include "vecto/core/rig_name_words.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <optional>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace vecto::ui::windows {

class RiggingSettingsPage final : public QWidget {
 public:
  explicit RiggingSettingsPage(QWidget* parent = nullptr);
  [[nodiscard]] bool dirty() const;
  // Saves the edited list; an error message (nothing saved) when a row is invalid.
  QString apply();
  std::function<void()> changed;

 private:
  void show_list(const core::RigSynonyms& synonyms);
  // The list as edited, or nullopt with `error` naming the first invalid row.
  [[nodiscard]] std::optional<core::RigSynonyms> edited(QString& error) const;
  void add_row(QTreeWidget* table);
  void remove_rows(QTreeWidget* table);
  void import_list();
  void export_list();
  // Shows a message under the list buttons and scrolls it into view.
  void show_feedback(const QString& text);
  void notify();

  core::RigSynonyms saved_;
  QTreeWidget* groups_{};
  QTreeWidget* qualifiers_{};
  QLineEdit* ignored_{};
  QLabel* feedback_{};
  bool loading_{};
};

}  // namespace vecto::ui::windows
