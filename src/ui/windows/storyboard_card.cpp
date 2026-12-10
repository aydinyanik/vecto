#include "storyboard_card.hpp"

#include "storyboard_voice.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/artboard_composition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/node_graph_clip_timing.hpp"
#include "vecto/core/storyboard_shot.hpp"
#include "vecto/core/storyboard_voice.hpp"

#include <QtCore/QSettings>
#include <QtCore/QStringList>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QTextLayout>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr double kPadding = 8;
constexpr double kLineGap = 2;
constexpr int kCameraLines = 2;
constexpr int kActionLines = 2;
constexpr int kDialogueLines = 2;

QFont bold(QFont font) {
  font.setBold(true);
  return font;
}

QFont italic(QFont font) {
  font.setItalic(true);
  return font;
}

// Draws `text` word-wrapped into at most `lines` lines inside `box`, the last one elided.
void draw_lines(QPainter& painter, const QRectF& box, const QString& text, int lines) {
  if (text.isEmpty() || lines <= 0) return;
  const QFontMetricsF metrics(painter.font());
  QTextLayout layout(text, painter.font());
  layout.beginLayout();
  double y = box.top();
  for (int line_index = 0; line_index < lines; ++line_index) {
    auto line = layout.createLine();
    if (!line.isValid()) break;
    line.setLineWidth(box.width());
    const auto start = line.textStart();
    auto shown = text.mid(start, line.textLength()).trimmed();
    if (line_index == lines - 1 && start + line.textLength() < text.size())
      shown = metrics.elidedText(text.mid(start).simplified(), Qt::ElideRight, box.width());
    painter.drawText(QRectF(box.left(), y, box.width(), metrics.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);
    y += metrics.height();
  }
  layout.endLayout();
}

double frame_rate(const core::Document& document, const core::Uuid& shot) {
  const auto* board = document.owning_artboard(shot);
  return board ? document.timeline(board->id).fps : document.timeline().fps;
}

}  // namespace

StoryboardTimeDisplay storyboard_time_display() {
  const QSettings settings;
  StoryboardTimeDisplay display;
  display.format = static_cast<StoryboardTimeFormat>(
      std::clamp(settings.value(QStringLiteral("storyboard/timeFormat"), 0).toInt(), 0, 2));
  display.show_range = settings.value(QStringLiteral("storyboard/showRange"), true).toBool();
  display.show_length = settings.value(QStringLiteral("storyboard/showLength"), true).toBool();
  return display;
}

void set_storyboard_time_display(const StoryboardTimeDisplay& display) {
  QSettings settings;
  settings.setValue(QStringLiteral("storyboard/timeFormat"), static_cast<int>(display.format));
  settings.setValue(QStringLiteral("storyboard/showRange"), display.show_range);
  settings.setValue(QStringLiteral("storyboard/showLength"), display.show_length);
}

QString storyboard_time_text(double seconds, double fps, StoryboardTimeFormat format) {
  switch (format) {
    case StoryboardTimeFormat::frames:
      return QString::number(std::lround(seconds * fps));
    case StoryboardTimeFormat::seconds:
      return QString::number(seconds, 'f', 2);
    case StoryboardTimeFormat::timecode:
      return QString::fromStdString(core::graph_timecode(seconds, fps));
  }
  return {};
}

std::optional<double> storyboard_time_value(const QString& text, double fps, StoryboardTimeFormat format) {
  const auto input = text.trimmed();
  if (input.isEmpty() || !(fps > 0)) return std::nullopt;
  bool ok{};
  if (format == StoryboardTimeFormat::frames) {
    const auto frames = input.toLongLong(&ok);
    return ok ? std::optional<double>(double(frames) / fps) : std::nullopt;
  }
  if (format == StoryboardTimeFormat::seconds || !input.contains(QLatin1Char(':'))) {
    const auto seconds = input.toDouble(&ok);
    if (!ok) return std::nullopt;
    return format == StoryboardTimeFormat::seconds ? seconds : seconds / fps;  // a bare timecode number is frames
  }
  // HH:MM:SS:FF, or its trailing parts (SS:FF, MM:SS:FF).
  const auto parts = input.split(QLatin1Char(':'));
  if (parts.size() > 4) return std::nullopt;
  const double rounded = std::round(fps);
  const std::array<double, 4> unit{3600 * rounded, 60 * rounded, rounded, 1};
  double frames = 0;
  for (qsizetype i = 0; i < parts.size(); ++i) {
    const auto value = parts[i].toLongLong(&ok);
    if (!ok || value < 0) return std::nullopt;
    frames += double(value) * unit[std::size_t(4 - parts.size() + i)];
  }
  return frames / fps;
}

StoryboardCardText storyboard_card_text(const core::Document& document, const core::Uuid& shot, int number,
                                        const StoryboardTimeDisplay& display) {
  StoryboardCardText text;
  const auto* group = document.find_group(shot);
  if (!group || !group->composition) return text;
  const auto& timing = *group->composition;
  const double fps = frame_rate(document, shot);
  text.title = QStringLiteral("%1  %2").arg(number).arg(QString::fromStdString(std::string(document.name_of(shot))));
  const double length = std::max(0.0, timing.out_seconds - timing.in_seconds);
  QStringList parts;
  if (display.show_range) {
    // The end shown is the shot's last frame, except in seconds, which show where it ends.
    const double last = display.format == StoryboardTimeFormat::seconds
        ? timing.out_seconds : std::max(timing.in_seconds, timing.out_seconds - 1.0 / fps);
    parts << storyboard_time_text(timing.in_seconds, fps, display.format) + QStringLiteral(" – ") +
                 storyboard_time_text(last, fps, display.format);
  }
  if (display.show_length) {
    auto shown = storyboard_time_text(length, fps, display.format);
    if (display.format == StoryboardTimeFormat::frames) shown += QStringLiteral(" f");
    if (display.format == StoryboardTimeFormat::seconds) shown += QStringLiteral(" s");
    parts << shown;
  }
  text.timing = parts.join(QStringLiteral(" · "));
  if (const auto* transition = core::shot_choice(timing.details, core::ShotDetail::transition))
    text.transition = QString::fromUtf8(transition->label.data(), qsizetype(transition->label.size()));
  text.camera = QString::fromStdString(core::shot_camera_line(timing.details));
  text.action = QString::fromStdString(timing.action);
  text.dialogue = QString::fromStdString(timing.dialogue);
  if (core::shot_has_voice(timing)) {
    const bool clip = !timing.voice_clip.text().empty() && document.raster.find_image(timing.voice_clip) != nullptr;
    auto name = storyboard_voice_label(QString::fromStdString(timing.voice)).section(u' ', 0, 0);
    text.voice = QStringLiteral("Voice: ") + name;
    text.voice_state = int(core::shot_voice_state(timing, clip));
  }
  return text;
}

StoryboardCardColors storyboard_card_colors(const QWidget* themed) {
  return {theme_color(QColor("#232421"), themed), theme_color(QColor("#2E2F2C"), themed),
          theme_color(QColor("#E8A468"), themed), theme_color(QColor("#E6E6E2"), themed),
          theme_color(QColor("#8E908A"), themed), theme_color(QColor("#161715"), themed),
          theme_color(QColor("#6A6C66"), themed), theme_color(QColor("#E5534B"), themed)};
}

StoryboardCardColors storyboard_print_colors() {
  return {QColor(Qt::white), QColor("#C8C8C8"), QColor("#C8C8C8"), QColor("#111111"),
          QColor("#666666"), QColor("#EFEFEF"), QColor("#999999"), QColor("#C2413A")};
}

StoryboardCardLayout storyboard_card_layout(QPointF origin, double width, double picture_aspect, const QFont& font,
                                            const StoryboardCardRows& rows) {
  const double line = QFontMetricsF(font).height();
  const double bold_line = QFontMetricsF(bold(font)).height();
  const double inner = width - 2 * kPadding;
  StoryboardCardLayout layout;
  layout.picture = QRectF(origin, QSizeF(width, width / std::max(0.2, picture_aspect)));
  double y = layout.picture.bottom() + kPadding;
  const auto take = [&](double height, bool shown) {
    if (!shown) return QRectF(origin.x() + kPadding, y, inner, 0);
    const QRectF row(origin.x() + kPadding, y, inner, height);
    y += height + kLineGap;
    return row;
  };
  layout.title = take(bold_line, true);
  layout.timing = take(line, rows.timing);
  layout.camera = take(kCameraLines * bold_line, rows.camera);
  layout.action = take(kActionLines * line, rows.text);
  layout.dialogue = take(kDialogueLines * line, rows.text);
  layout.card = QRectF(origin, QSizeF(width, y - origin.y() + kPadding - kLineGap));
  return layout;
}

StoryboardCardPart storyboard_card_part(const StoryboardCardLayout& layout, QPointF point) {
  if (!layout.card.contains(point)) return StoryboardCardPart::none;
  if (layout.picture.contains(point)) return StoryboardCardPart::picture;
  // Each line's whole row, including the padding beside it, belongs to that line.
  const auto row = [&](const QRectF& part) {
    return QRectF(layout.card.left(), part.top() - kLineGap / 2, layout.card.width(), part.height() + kLineGap);
  };
  if (row(layout.title).contains(point)) return StoryboardCardPart::title;
  if (row(layout.timing).contains(point)) return StoryboardCardPart::timing;
  if (row(layout.camera).contains(point)) return StoryboardCardPart::camera;
  if (row(layout.action).contains(point)) return StoryboardCardPart::action;
  if (point.y() >= layout.dialogue.top() - kLineGap) return StoryboardCardPart::dialogue;
  return StoryboardCardPart::none;
}

void paint_storyboard_card(QPainter& painter, const StoryboardCardLayout& layout, const StoryboardCardText& text,
                           const QPixmap& picture, const StoryboardCardColors& colors, const QFont& font,
                           bool selected, bool placeholders, double corner_radius) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  QPainterPath outline;
  outline.addRoundedRect(layout.card.adjusted(0.5, 0.5, -0.5, -0.5), corner_radius, corner_radius);
  painter.fillPath(outline, colors.surface);
  // The picture fills the card's top edge to edge, inside its rounded corners.
  painter.save();
  painter.setClipPath(outline);
  painter.fillRect(layout.picture, colors.picture_background);
  if (!picture.isNull()) {
    const auto size = QSizeF(picture.size()).scaled(layout.picture.size(), Qt::KeepAspectRatioByExpanding);
    const QRectF target(layout.picture.center() - QPointF(size.width() / 2, size.height() / 2), size);
    painter.setClipRect(layout.picture, Qt::IntersectClip);
    painter.drawPixmap(target, picture, picture.rect());
  }
  painter.restore();
  painter.setPen(QPen(selected ? colors.border_selected : colors.border, selected ? 2 : 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(outline);

  const auto hint = [&](const QRectF& box, const QString& value, const QString& placeholder, const QFont& face,
                        const QColor& color, int lines) {
    painter.setFont(face);
    if (!value.isEmpty()) {
      painter.setPen(color);
      draw_lines(painter, box, value, lines);
    } else if (placeholders) {
      painter.setPen(colors.placeholder);
      draw_lines(painter, box, placeholder, 1);
    }
  };
  // The voice-over's speech icon at the title's right end (the editor only, not on paper).
  auto title = layout.title;
  if (placeholders && text.voice_state != int(core::ShotVoiceState::none)) {
    const double side = std::floor(std::min(title.height(), 16.0));
    const QRectF icon(title.right() - side, title.center().y() - side / 2, side, side);
    const auto state = core::ShotVoiceState(text.voice_state);
    const auto color = state == core::ShotVoiceState::stale ? colors.alert : colors.dim;
    const qreal dpr = painter.device() ? painter.device()->devicePixelRatioF() : 1.0;
    const auto pixmap = ui_icon_pixmap(u"message-circle", QSize(int(side), int(side)), color.name().toLatin1(), dpr);
    painter.save();
    if (state == core::ShotVoiceState::missing) painter.setOpacity(0.45);
    if (!pixmap.isNull()) painter.drawPixmap(icon, pixmap, QRectF(pixmap.rect()));
    painter.restore();
    title.setRight(icon.left() - 4);
  }
  painter.setFont(bold(font));
  painter.setPen(colors.text);
  painter.drawText(title, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetricsF(painter.font()).elidedText(text.title, Qt::ElideRight, title.width()));
  auto timing = text.timing;
  if (!text.transition.isEmpty())
    timing += (timing.isEmpty() ? QString{} : QStringLiteral("   ")) + text.transition + QStringLiteral(" →");
  if (!text.voice.isEmpty()) timing += (timing.isEmpty() ? QString{} : QStringLiteral("   ")) + text.voice;
  painter.setFont(font);
  painter.setPen(colors.dim);
  painter.drawText(layout.timing, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetricsF(font).elidedText(timing, Qt::ElideRight, layout.timing.width()));
  hint(layout.camera, text.camera, QStringLiteral("+ Add camera"), bold(font), colors.text, kCameraLines);
  hint(layout.action, text.action, QStringLiteral("+ Add action"), font, colors.text, kActionLines);
  hint(layout.dialogue, text.dialogue.isEmpty() ? QString{} : QStringLiteral("“%1”").arg(text.dialogue),
       QString{}, italic(font), colors.dim, kDialogueLines);
  painter.restore();
}

}  // namespace vecto::ui::windows
