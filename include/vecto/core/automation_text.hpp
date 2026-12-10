#pragma once
// API-013 text and typography over explicit IDs (docs/slices/API-013-text.md): point/area/Artistic Text
// creation, Unicode range edits and character/paragraph typography through the desktop's in-place
// editing session and inspector command, a side-effect free describe, the typography catalog and the
// installed font faces. Indices are Unicode code points; the native model stores UTF-8.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/text_typography_intent.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kTextContentBytes = 4096, kTextTargets = 16, kTextDescribedBytes = 16384,
                             kTextDescribedSpans = 256, kTextStyleEdits = 32, kTextFontPage = 256;

// Code point index -> UTF-8 byte offset of valid UTF-8; nullopt past the end.
[[nodiscard]] std::optional<std::size_t> text_code_point_offset(std::string_view utf8, std::size_t index) noexcept;
// UTF-8 byte offset -> code point index (counts lead bytes before `offset`).
[[nodiscard]] std::size_t text_code_point_index(std::string_view utf8, std::size_t offset) noexcept;

struct TextFontsResult final {
  FontBrowserStatus status{FontBrowserStatus::ready};
  std::string message;
  std::vector<FontFaceInfo> faces;  // the requested page
  std::size_t total{};
};

struct TextSpanDescription final {
  std::size_t start{}, end{};  // code points
  TextStyleOverride style;
};
struct TextRangeDescription final {
  std::string id;
  std::size_t start{}, end{};  // code points
};
struct TextTrackDescription final {
  std::string property;
  bool enabled{};
  std::size_t keys{};
};
struct TextDescription final {
  Uuid id;
  std::string kind;     // point, area or artistic
  std::string content;  // at most kTextDescribedBytes, cut at a code point
  bool content_truncated{};
  std::size_t length{}, bytes{};
  FontRequest font;
  double size{}, tracking{}, leading{};
  TextAlignment alignment{TextAlignment::start};
  double frame_width{}, frame_height{};
  std::optional<ArtisticTextPathIntent> path;
  std::optional<Uuid> contour;  // the bound Curve contour's ID
  TextTypographyValues typography;
  std::vector<TextSpanDescription> spans;
  std::size_t span_count{};
  std::vector<TextRangeDescription> ranges;
  std::vector<TextTrackDescription> tracks;
};
struct TextDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<TextDescription> targets;
  AutomationState state;
};

enum class TextEditKind { create, replace, style };
enum class TextObjectKind { point, area, artistic };
enum class TextSpace { world, artboard };
struct TextFontSpec final {
  std::string family;
  std::optional<std::string> style;
  std::optional<double> weight;
  std::optional<double> stretch;
};
using TextStyleEdit = std::pair<std::string, TextTypographyValue>;
struct TextEditRequest final {
  TextEditKind kind{TextEditKind::create};
  std::string content;                          // create, replace
  TextObjectKind object{TextObjectKind::point};  // create
  TextSpace space{TextSpace::world};             // create (point/area)
  Point position;                                // create (point)
  Rect frame;                                    // create (area): x, y, width, height
  std::string path, contour;                     // create (artistic); contour empty: the first
  double path_start{};                           // create (artistic)
  std::optional<TextFontSpec> font;              // create
  std::string target;                            // replace, style
  std::optional<std::pair<std::size_t, std::size_t>> range;  // replace (required), style (optional)
  std::vector<TextStyleEdit> edits;              // style
};
struct TextEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created, selection;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
