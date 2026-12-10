#pragma once
// One Storyboard shot card (docs/features/painting-and-animation.md Stage 12b), shared by
// the Storyboard editor and the printed storyboard so both draw the same card: the shot's
// picture edge to edge, then its title, timing, camera line, Action and Dialogue.
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QRectF>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QFont>
#include <QtGui/QPixmap>

#include <optional>

class QPainter;
class QWidget;

namespace vecto::core {
class Document;
}

namespace vecto::ui::windows {

// How the cards show time (the Storyboard's settings flyout; a per-user preference).
enum class StoryboardTimeFormat : int { frames, seconds, timecode };
struct StoryboardTimeDisplay final {
  StoryboardTimeFormat format{StoryboardTimeFormat::frames};
  bool show_range{true};   // Start – End
  bool show_length{true};
  friend bool operator==(const StoryboardTimeDisplay&, const StoryboardTimeDisplay&) = default;
};
[[nodiscard]] StoryboardTimeDisplay storyboard_time_display();
void set_storyboard_time_display(const StoryboardTimeDisplay& display);

// `seconds` in `format` at `fps`: "42" (frames), "1.40" (seconds) or "00:00:01:12".
[[nodiscard]] QString storyboard_time_text(double seconds, double fps, StoryboardTimeFormat format);
// Reads text in `format` back to seconds; nothing when it cannot be read.
[[nodiscard]] std::optional<double> storyboard_time_value(const QString& text, double fps, StoryboardTimeFormat format);

// The text a card shows for `shot`, numbered `number` (1-based) on its board.
struct StoryboardCardText final {
  QString title;       // "2  Shot 2"
  QString timing;      // "42 – 89 · 48 f", per the time display
  QString transition;  // "Dissolve" or empty
  QString camera;      // core::shot_camera_line, or empty
  QString action;
  QString dialogue;
  QString voice;  // "Voice: Heart", or empty without a voice
  // The voice-over's state, shown as a speech icon by the title in the editor: dim when current,
  // faint before the first Generate Voice, red when the dialogue, voice or length changed since.
  int voice_state{};  // core::ShotVoiceState
};
[[nodiscard]] StoryboardCardText storyboard_card_text(const core::Document& document, const core::Uuid& shot,
                                                      int number, const StoryboardTimeDisplay& display);

// The parts of a card a click can land on.
enum class StoryboardCardPart { none, picture, title, timing, camera, action, dialogue };

struct StoryboardCardColors final {
  QColor surface, border, border_selected, text, dim, picture_background, placeholder;
  QColor alert;  // a voice-over that needs Generate Voice again
};
// The interface theme's colors for `themed` (the editor).
[[nodiscard]] StoryboardCardColors storyboard_card_colors(const QWidget* themed);
// Dark text on white paper (printing).
[[nodiscard]] StoryboardCardColors storyboard_print_colors();

// Card geometry for a card `width` wide whose pictures have `picture_aspect` (width /
// height). Every card of a board has the same height, so rows line up.
struct StoryboardCardLayout final {
  QRectF card, picture, title, timing, camera, action, dialogue;
};
// The card's optional lines; a hidden line takes no room, so the card gets shorter.
struct StoryboardCardRows final {
  bool timing{true};
  bool camera{true};
  bool text{true};  // Action and Dialogue
};
[[nodiscard]] StoryboardCardLayout storyboard_card_layout(QPointF origin, double width, double picture_aspect,
                                                          const QFont& font, const StoryboardCardRows& rows = {});
[[nodiscard]] StoryboardCardPart storyboard_card_part(const StoryboardCardLayout& layout, QPointF point);

// Paints the card. Empty camera/Action lines show a dimmed "+ Add …" hint when
// `placeholders` is set (the editor), and nothing when printing.
void paint_storyboard_card(QPainter& painter, const StoryboardCardLayout& layout, const StoryboardCardText& text,
                           const QPixmap& picture, const StoryboardCardColors& colors, const QFont& font,
                           bool selected, bool placeholders, double corner_radius);

}  // namespace vecto::ui::windows
