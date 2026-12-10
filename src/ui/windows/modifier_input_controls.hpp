#pragma once

#include "inspector_refresh.hpp"
#include "vecto/core/modifier_input.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class QVBoxLayout;
class QLineEdit;

namespace vecto::ui::windows {

// The Input tab of every modifier with an Input (docs/features/fields-effectors.md,
// Object Input), and of Selection Set Fields: ordered name-pattern rows, and for
// modifiers Unselected and Contour Match. Rows of
// several selected modifiers edit together by position; differing values show as mixed.
class ModifierInputControls final : public QWidget {
 public:
  ModifierInputControls(core::EditorServices& editor, std::function<void()> committed,
                        std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();
  // Adds a row reading `set_pattern` to every edited modifier (Add menu, Object Manager drops).
  void add_row(std::string set_pattern);

 protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  [[nodiscard]] std::vector<core::Uuid> owners() const;
  [[nodiscard]] const core::ModifierInput* stored(const core::Uuid& owner) const;
  void rebuild();
  void build_row(QVBoxLayout& layout, std::size_t index);
  void build_options(QVBoxLayout& layout);
  // Applies `change` to each edited modifier's Input as one undo step.
  void apply(const std::function<void(core::ModifierInput&, const core::Uuid&)>& change);
  void edit_row(std::size_t index, const std::function<void(core::InputRow&)>& change);
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::optional<std::size_t> row,
                                                                     std::string_view member) const;
  // The displayed value of a keyable member, or empty when the modifiers differ.
  [[nodiscard]] std::optional<core::AnimationValue> shown(std::optional<std::size_t> row, std::string_view member) const;
  // A row's pattern, or empty when the modifiers differ.
  [[nodiscard]] std::optional<std::string> pattern(std::size_t row, bool objects) const;
  [[nodiscard]] bool row_matches(std::size_t row) const;
  // The set names that reach the edited modifiers (Add menu and Set suggestions).
  [[nodiscard]] std::vector<core::InputSetName> catalog() const;
  void accept_set_drops(QLineEdit* field, std::size_t row);
  // Suggests set names (or with `objects`, the names of objects owning them) below a
  // row's field: all of them when an empty or * field is clicked or the field is
  // cleared, filtered while typing; Tab completes and commits.
  void suggest_names(QLineEdit* field, std::size_t row, bool objects);
  void finish(core::ActionResult result);

  core::EditorServices& editor_;
  std::function<void()> committed_;
  std::function<void(QString)> failed_;
  InspectorRefresh refresh_;
  QVBoxLayout* layout_{};
  QWidget* content_{};
};

}  // namespace vecto::ui::windows
