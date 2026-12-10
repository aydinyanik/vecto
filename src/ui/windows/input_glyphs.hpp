#pragma once

#include <QtCore/QString>
#include <QtCore/Qt>
class QFont;
class QPainter;

namespace vecto::ui::windows {
// Shared status-bar and tooltip input symbols. Returns the occupied logical width.
int input_glyph(QPainter* painter, const QFont& font, const QString& key,
                int x, int mid, Qt::KeyboardModifiers held = Qt::NoModifier,
                bool accent_keycaps = false);
QString input_glyph_html(const QFont& font, const QString& key);
} // namespace vecto::ui::windows
