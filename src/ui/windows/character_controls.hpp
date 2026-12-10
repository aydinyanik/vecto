#pragma once
// The Character section of Attributes (retargeting slice R1; plan section 10.1): the
// Character Definition of the selected character root (a selected part shows only its chain and
// Edit Character). Chains, Root and Size; Suggest Chains shows its result as a
// pending suggestion until Accept. A chain row made active is drawn stronger on the canvas,
// and its Pick button turns canvas clicks into part assignments (character_edit_state.hpp).
// Definitions are rig setup and never animated.
#include "vecto/core/action_result.hpp"
#include "vecto/core/character_suggest.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;
class QVBoxLayout;
namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {
class CharacterPoseControls;

// Suggests chains for `owner` with the installed synonym list and keeps the result
// pending (not in the document) until the Character section accepts or discards it.
void suggest_character_chains(core::EditorServices&, const core::Uuid& owner);

class CharacterControls final : public QWidget {
 public:
  CharacterControls(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                    QWidget* parent);
  // Visible rows (0 hides the section).
  int refresh();

 private:
  struct ChainRow final {
    core::Uuid id;
    QWidget* row{};
    QToolButton* pick{};
    QToolButton* more{};
    QLabel* detail{};
  };

  void refresh_part(const core::CharacterDefinition& definition, const core::Uuid& part);
  void rebuild(const core::CharacterDefinition& shown, bool pending);
  void add_chain_row(const core::CharacterDefinition& shown, std::size_t index, bool pending);
  void add_part_rows(QVBoxLayout* column, const core::CharacterChain& chain, bool pending);
  // The measured text of each chain row and of Size, refreshed after any document edit.
  void update_measurements();
  // The active chain's highlight and the Pick buttons, after the shared state changed.
  void sync_chain_state();
  void activate_chain(const core::Uuid& chain);
  void chain_menu(std::size_t index, QWidget* anchor);
  void edit(const std::function<void(core::CharacterDefinition&)>& change, const char* label);
  void report(const core::ActionResult& result);
  [[nodiscard]] std::vector<core::Uuid> selected_parts() const;

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid owner_;
  std::optional<core::CharacterDefinition> shown_;
  bool shown_pending_{};
  std::uint64_t shown_revision_{};
  QToolButton* title_{};  // GAME-046: the folding section header
  QLabel *problem_{}, *pending_{}, *size_value_{}, *compact_text_{};
  QWidget *compact_{}, *full_{};
  QComboBox *root_{}, *size_{};
  QWidget* pending_buttons_{};
  QVBoxLayout* chains_{};
  std::vector<ChainRow> chain_rows_;
  QPushButton *suggest_{}, *add_chain_{}, *remove_{};
  CharacterPoseControls* pose_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
