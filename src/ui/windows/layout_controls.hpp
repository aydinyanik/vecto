#pragma once
#include "slice001_controls.hpp"
#include "edit_gesture.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/layout_channels.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QGridLayout>
#include <QtGui/QStandardItemModel>
#include <map>
#include <array>

namespace vecto::ui::windows {
class LayoutControls final : public QScrollArea {
 public:
  LayoutControls(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void()> preview, std::function<void(QString)> failed,
                 QWidget* parent = nullptr);
  static bool available(const core::EditorServices& editor);
  void refresh();
 private:
  struct Row {
    std::string id;
    QWidget* host{};
    std::size_t group{};
    NumericField* number{};
    MixedStateCheckBox* check{};
    QComboBox* combo{};
    AnimationKeyButton* key{};
  };
  struct Group { std::string id; CollapsibleAttributeSection* section{}; QGridLayout* grid{}; };
  static double number(const core::AnimationValue& value);
  static std::string leaf(const std::string& id);
  static std::optional<std::pair<std::size_t, int>> track_address(const std::string& id);
  static QString choice_label(const std::string& id, const QString& value);
  void rebuild(const std::map<std::string, core::LayoutProperty>& properties, const std::vector<std::string>& order);
  void refresh_choices(Row& row, const core::Document& sampled);
  void refresh_visibility(const std::vector<core::PropertyDescriptor>& descriptors);
  void finish(const core::ActionResult& result);
  void commit();
  void cancel();
  void variant_action(core::LayoutEditAction action);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  CollapsibleAttributeSection* variants_{}; QComboBox* selector_{}; QLineEdit* name_{};
  QWidget* fields_host_{}; QVBoxLayout* fields_layout_{}; QPushButton* fit_{}; QLabel* status_{}; QLabel* size_readout_{};
  std::vector<QPushButton*> variant_actions_;
  std::vector<Row> rows_; std::vector<Group> groups_;
  std::array<int, 2> track_selection_{}, track_counts_{};
  std::array<QComboBox*, 2> track_selectors_{};
  std::map<std::string, bool> folds_;
  std::string schema_, variant_; bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }};
};
#include "layout_controls_fields.inc"
} // namespace vecto::ui::windows
