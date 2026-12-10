#pragma once
// The canvas Channel Picker (docs/features/procedural-materials.md, section 6.1): while an
// object with several graph outputs (or an output and a connected Viewer) is selected, it takes
// the mode switch's place and chooses what the canvas draws in the object's place. View state of
// this session, never authored or rendered.

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/graph_image_outputs.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <vector>

class QMenu;

namespace vecto::core {
class Document;
struct EditorServices;
}  // namespace vecto::core

namespace vecto::ui::windows {

// One choice of the picker: an output (Main first) or a graph's Viewer.
struct CanvasChannelChoice final {
  QString label;
  core::GraphChannelView view;
  bool main{};
  bool data{};
};
// `object`'s choices: its outputs after stacking, then a Viewer per enabled graph with a
// connected Viewer. Empty when it draws no graph output.
[[nodiscard]] std::vector<CanvasChannelChoice> canvas_channel_choices(const core::Document& document,
                                                                      const core::Uuid& object);

class CanvasChannelPicker final : public QWidget {
 public:
  CanvasChannelPicker(core::EditorServices& editor, std::function<void()> changed, QWidget* parent = nullptr);

  // Follows the selected object; true when it has two or more choices, so the picker shows.
  bool set_object(const std::optional<core::Uuid>& object);
  [[nodiscard]] const std::vector<CanvasChannelChoice>& choices() const noexcept { return choices_; }
  // The choice the canvas shows for the object (Main when the stored view no longer resolves).
  [[nodiscard]] std::size_t current() const;
  void choose(const core::GraphChannelView& view);

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void changeEvent(QEvent* event) override;

 private:
  [[nodiscard]] QFont label_font() const;
  [[nodiscard]] QString current_label() const;
  void update_layout();
  void open_menu();
  core::EditorServices& editor_;
  std::function<void()> changed_;
  core::Uuid object_;
  std::vector<CanvasChannelChoice> choices_;
  QMenu* menu_{};
};

}  // namespace vecto::ui::windows
