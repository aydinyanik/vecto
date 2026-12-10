#pragma once

#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

// Wordmark banner of the About dialog. Triple-clicking the wordmark starts a
// Snake game in which the wordmark is the level's wall; it only ticks while
// a game runs.
[[nodiscard]] QWidget* create_about_snake(QWidget* parent);

}  // namespace vecto::ui::windows
