#pragma once
#include "../../application/generate_property_eligibility.hpp"
#include "vecto/core/property_definitions.hpp"

#include "vecto/core/editor_types.hpp"
#include "../numeric_field_factory.hpp"
#include "component_animation_controls.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"
#include "effector_field_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "compact_appearance_color_control.hpp"
#include "cloner_property_defaults.hpp"
#include "cloner_inspector_layout.hpp"
#include "attribute_group_header.hpp"
#include "property_reset.hpp"
#include "edit_gesture.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <unordered_set>
#include <unordered_map>
#include <vector>

namespace vecto::ui::windows {

// Slice 010 Cloner Attributes. Every numeric editor is a ScrubField-backed
// NumericField and uses the shared begin/stream/commit/Escape transaction path.
class ClonerControls final : public QWidget {
 public:
  ClonerControls(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void()> preview, std::function<void(QString)> failed,
                 QWidget* parent = nullptr, bool points_only = false);
  QWidget* sources_page() const;
  QWidget* child_transforms_page() const;
  QWidget* display_page() const;

  void refresh();

 private:
  static void clear(QFormLayout& form);
  QLabel* source_count_{};
  void refresh_source_count();

  bool show_property(std::string_view id) const;

  struct NumericPair final {
    QString group;
    std::string_view second_id;
    QString first_label{QStringLiteral("X")};
    QString second_label{QStringLiteral("Y")};
    // Optional third field on the same row (the Z axis).
    std::string_view third_id{};
    QString third_label{QStringLiteral("Z")};
  };

  static std::optional<NumericPair> numeric_pair(std::string_view id);

  void add_number_pair(QFormLayout& form, const core::PropertyDescriptor& first,
                       const core::PropertyDescriptor& second, const core::PropertyDescriptor* third,
                       const NumericPair& pair);

  static bool reference_property(std::string_view id);

  void add_reference(QFormLayout& form, const core::PropertyDescriptor& descriptor);

  void add_fibonacci_preset(QFormLayout& form);

  void add_distribution(const core::PropertyDescriptor& descriptor);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void()> preview_;
  std::function<void(QString)> failed_;
  QWidget *distribution_{}, *sources_{}, *transform_{}, *appearance_{};
  QFormLayout *distribution_form_{}, *sources_form_{}, *transform_form_{},
      *appearance_form_{};
  bool points_only_{};
  EditGesture numeric_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }};
  InspectorRefresh refresh_;
  InspectorRowFactory rows_{editor_, refresh_, numeric_edit_,
      {.number_row = QStringLiteral("ClonerScrub_"), .number_field = {},
       .check = QStringLiteral("ClonerCheck_"), .choice = QStringLiteral("ClonerEnum_"),
       .label = QStringLiteral("ClonerLabel_"), .stream = "Cloner Attributes", .color = "Point Color",
       .edit = "Edit Cloner Attribute", .reset = "Reset Distribution Attribute", .center_checks = true},
      [this](std::string_view id) { return cloner_default_value(id, points_only_); },
      [this] { changed_(); }, [this] { preview_(); },
      [this](QString message) { failed_(std::move(message)); }};
  QScrollArea *distribution_page_{},*sources_page_{},*transform_page_{},*display_page_{};
};

}  // namespace vecto::ui::windows
