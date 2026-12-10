#pragma once
// The Retarget window's map between two defined characters (plan section 10.2): one row per source
// chain with its target chain and Transfer, Suggest (pending rows until Accept) and Mirror, Root
// (Root Motion, Target Faces, Size Ratio) and the Unpaired items with Skip. Every edit goes straight
// into the document as one undo step; the first one also makes the map.
#include "vecto/core/action_result.hpp"
#include "vecto/core/retarget_map.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QEvent;
class QGridLayout;
class QLabel;
class QPushButton;
class QToolButton;
class QVBoxLayout;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto::ui::windows {
class RetargetPartTrees;

class RetargetMapSection final : public QWidget {
 public:
  RetargetMapSection(core::EditorServices& editor, std::function<void(const core::ActionResult&)> after,
                     QWidget* parent);

  // Rebuilds for the map from `source` to `target` (both defined), reporting against the clip source
  // `clip` when it is not empty. Suggestions stay pending while the pair of characters stays.
  void show_map(const core::Uuid& source, const core::Uuid& target, const core::Uuid& clip);
  [[nodiscard]] const core::RetargetMapReport& report() const noexcept { return report_; }
  // The map in the document, or null before the first edit makes it.
  [[nodiscard]] const core::RetargetMap* stored_map() const;
  // The stored map's ID, making the map first when it does not exist yet; empty when that failed.
  [[nodiscard]] core::Uuid ensure_map();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  // A row's canvas Pick (character_edit_state.hpp, RetargetCanvasState): the row's source chain and grid line.
  struct RowPick final {
    core::Uuid chain;
    QPointer<QToolButton> pick;
    int line{};
  };
  void build_pairs_column(QVBoxLayout* column);
  void build_settings_column(QVBoxLayout* column);
  void rebuild_pairs();
  void add_pair_row(std::size_t index, int line);
  void rebuild_unpaired();
  void refresh_root();
  void suggest();
  void mirror();
  void accept(const std::vector<core::RetargetChainPair>& pairs);
  void reject(const core::Uuid& source_chain);
  // Applies `change` to the map as one undo step (making the map first when needed).
  void edit(const std::function<void(core::RetargetMap&)>& change);
  // Pairs `source_chain` with `target_chain` (empty unpairs), taking the target chain from any other row.
  void set_pair_target(const core::Uuid& source_chain, const core::Uuid& target_chain);
  // A canvas click while a row is armed: pairs the chains and returns the status-bar message.
  [[nodiscard]] QString pair_from_canvas(const core::Uuid& source_chain, const core::Uuid& target_chain);
  void commit_size_ratio();
  [[nodiscard]] const core::CharacterDefinition* source_definition() const;
  [[nodiscard]] const core::CharacterDefinition* target_definition() const;

  core::EditorServices& editor_;
  std::function<void(const core::ActionResult&)> after_;
  core::Uuid source_;
  core::Uuid target_;
  core::Uuid clip_;
  core::Uuid draft_id_;  // the map's ID before the first edit stores it
  core::RetargetMap map_;
  core::RetargetMapReport report_;
  std::vector<core::RetargetChainPair> pending_;
  QString suggest_note_;
  bool refreshing_{};
  QLabel* pairs_title_{};
  QGridLayout* pairs_{};
  QWidget* pairs_host_{};
  std::vector<RowPick> row_picks_;
  QWidget* pending_bar_{};
  QLabel* pending_text_{};
  QLabel* target_only_{};
  QPushButton* suggest_{};
  QPushButton* mirror_{};
  RetargetPartTrees* trees_{};
  QLabel* root_part_{};
  QComboBox* root_motion_{};
  QLabel* faces_label_{};
  QComboBox* facing_{};
  ScrubbableDoubleSpinBox* size_ratio_{};
  QLabel* measured_{};
  QLabel* unpaired_title_{};
  QGridLayout* unpaired_{};
  QWidget* unpaired_host_{};
};

}  // namespace vecto::ui::windows
