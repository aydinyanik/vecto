#pragma once

#include "vecto/application/setup_interface.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <optional>
#include <vector>

namespace vecto::ui::windows {
// Shared, draft-only layout surface for Custom and Asset interface authoring.
// Value previews are inert: selecting them edits their defaults in Settings.
class InterfaceLayoutEditor final : public QWidget {
 public:
  explicit InterfaceLayoutEditor(QWidget* parent = nullptr);
  void set_controls(application::SetupInterface controls);
  [[nodiscard]] application::SetupInterface controls() const { return controls_; }
  [[nodiscard]] std::optional<core::Uuid> selected_id() const { return selected_; }
  [[nodiscard]] bool selected_group() const;
  void add_widget(application::SetupWidget widget);
  void add_group(core::CustomPropertyGroup group);
  void remove_selected();
  void move_selected(int direction);
  void update_widget(application::SetupWidget widget);
  void update_group(core::CustomPropertyGroup group);
  std::function<void()> changed_selection;
  std::function<void()> layout_changed;

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;

 private:
  struct Card { core::Uuid id; bool group{}; QRect rect; QWidget* preview{}; };
  enum class Placement { before, after, inside, left, right, end };
  struct Drop { std::optional<core::Uuid> target; Placement placement{Placement::end}; QRect marker; };
  void rebuild();
  void arrange();
  void select(std::optional<core::Uuid> id);
  void normalize_rows();
  void changed();
  [[nodiscard]] const Card* card_at(QPoint position) const;
  [[nodiscard]] Drop drop_at(QPoint position) const;
  void apply_drop(const Drop& drop);
  application::SetupInterface controls_;
  std::vector<Card> cards_;
  std::optional<core::Uuid> selected_;
  QPoint pressed_;
  bool pressed_active_{};
  bool dragging_{};
  Drop drop_;
};
}  // namespace vecto::ui::windows
