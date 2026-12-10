#pragma once
#include "vecto/core/kaleidoscope.hpp"
#include <QtGui/QIcon>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
// Small layout diagrams, not document artwork or a second effect renderer.
QIcon kaleidoscope_pattern_preview(core::KaleidoscopePattern pattern);
} // namespace vecto::ui::windows
