#pragma once
// GAME-032: the SKINS group inside Game Export (owner decision D11 rules 1, 5 and 7; mock-up
// GAME-032-slots-skins.html): Active Skin (a keyable Step choice of None or a Skin, shown while
// the character has Skins), the Skin rows (name, layer and drawing pairs, the row's "..." menu
// with Rename... and Delete; the active Skin's row has the accent outline), the empty-state
// text and New Skin from Current. The rows are the Actions list's rows (AttributeListRow).
#include "vecto/core/document_primitives.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;
namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

class AnimationKeyButton;
class AttributeListRow;

class GameCharacterSkinsControls final : public QWidget {
 public:
  GameCharacterSkinsControls(core::EditorServices& editor, std::function<void()> changed,
                             std::function<void(QString)> failed, QWidget* parent);
  // Shows the Skins of the character defined on `root`.
  void refresh(const core::Uuid& root);

 private:
  void rebuild_rows();
  void row_menu(const core::Uuid& skin, QWidget* anchor);
  void after(bool ok, const std::string& message);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid root_;
  bool refreshing_{};
  QWidget* active_row_{};
  QComboBox* active_{};
  AnimationKeyButton* key_{};
  QVBoxLayout* rows_layout_{};
  std::vector<AttributeListRow*> rows_;
  QLabel* empty_{};
  QPushButton* new_skin_{};
};

}  // namespace vecto::ui::windows
