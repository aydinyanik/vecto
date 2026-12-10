#pragma once

#include "vecto/core/document_value_types.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <memory>
#include <optional>

namespace vecto::ui::windows {

class BrushPanel;

// Per-user brush shortcuts. The panel owns the library and applies every brush;
// this view only remembers preset identities, their order and its display mode.
class BrushShelf final : public QWidget {
 public:
  // The panel is borrowed from the same desktop window and outlives this view's use.
  BrushShelf(BrushPanel& panel, std::function<void()> open_library, QWidget* parent);
  ~BrushShelf() override;
  void refresh();
  void recordBrushUse(std::optional<core::Uuid> preset);

 protected:
  void showEvent(QShowEvent* event) override;
  bool event(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void setFavoritesMode(bool favorites);
  void toggleCurrentFavorite();
  void persist();
  void updateScrolling();

  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto::ui::windows
