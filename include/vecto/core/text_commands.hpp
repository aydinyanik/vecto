#pragma once
// Text commands: text editing sessions, character and effector selections, IME composition, typing
// attributes, the text creation font and the font list.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `text`; borrows the owning Editor, which outlives it.
class TextCommands final {
 public:
  explicit TextCommands(EditorCore& editor) noexcept : editor_(editor) {}
  TextCommands(const TextCommands&) = delete;
  TextCommands& operator=(const TextCommands&) = delete;
  void fail_font_refresh(std::string message);
  void finish_font_refresh(std::vector<FontFaceInfo> faces);
  void begin_font_refresh();
  [[nodiscard]] const FontRequest& text_creation_font() const noexcept;
  // Application preference, not document/history state; copied by text creation.
  ActionResult set_text_creation_font(FontRequest font);
  ActionResult set_typing_attributes(TextStyleOverride attributes);
  ActionResult cancel_text_edit();
  ActionResult commit_text_edit();
  ActionResult cancel_ime_composition();
  ActionResult commit_ime_composition(std::string_view committed_utf8,
                                      std::size_t start, std::size_t end);
  ActionResult commit_ime_composition();
  ActionResult update_ime_composition(std::string utf8);
  ActionResult move_text_caret(bool forward, bool visual = false, bool extend = false);
  ActionResult delete_text_backward();
  ActionResult replace_text_selection(std::string_view utf8);
  ActionResult set_text_selection(std::size_t anchor, std::size_t caret);
  ActionResult edit_text_effector_selections(const std::vector<Uuid>& targets,
      std::optional<SelectionSetRef> selection, std::optional<SelectionSetRef> replaced = {});
  ActionResult edit_character_selection(const Uuid& owner, std::string_view set,
                                       std::string name, std::string_view action);
  ActionResult begin_text_edit(const Uuid& id);
  [[nodiscard]] FontBrowserResult search_fonts(std::string_view query) const;
  [[nodiscard]] const std::vector<FontFaceInfo>& fonts() const noexcept;
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
