#include "vecto/core/automation_text.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/text_typography.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <unordered_map>

// API-013: Text creation with explicit content, code-point range replacement and range/whole-object
// typography through the desktop's in-place text session and inspector command
// (docs/slices/API-013-text.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
bool same_name(std::string_view left, std::string_view right) {
  return std::ranges::equal(left, right, [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}
bool finite(Point point) { return std::isfinite(point.x) && std::isfinite(point.y); }
Refusal content_refusal(std::string_view content, bool allow_empty) {
  if (content.size() > kTextContentBytes) return LifecycleRefusal{"limit_exceeded", "Text content is at most 4096 UTF-8 bytes"};
  if (content.empty() && !allow_empty) return invalid("Text content must not be empty");
  if (!valid_utf8(content)) return invalid("Text content must be UTF-8");
  return std::nullopt;
}
// The installed faces of `family` (case-insensitive), the editor's font browser list.
std::vector<const FontFaceInfo*> faces_of(const std::vector<FontFaceInfo>& fonts, std::string_view family) {
  std::vector<const FontFaceInfo*> result;
  for (const auto& face : fonts) if (same_name(face.family, family)) result.push_back(&face);
  return result;
}
// An installed family and one of its face styles (default Regular, else the first face).
Refusal creation_font(const std::vector<FontFaceInfo>& fonts, const TextFontSpec& spec, FontRequest& font) {
  const auto faces = faces_of(fonts, spec.family);
  if (faces.empty()) return LifecycleRefusal{"unknown_font", "No installed font family is named " + spec.family};
  const FontFaceInfo* face = faces.front();
  const std::string_view wanted = spec.style ? std::string_view(*spec.style) : std::string_view("Regular");
  const auto match = std::ranges::find_if(faces, [&](const FontFaceInfo* f) { return same_name(f->style, wanted); });
  if (match != faces.end()) face = *match;
  else if (spec.style) return LifecycleRefusal{"unknown_font", spec.family + " has no style " + *spec.style};
  font = {face->family, face->style, static_cast<double>(face->weight), face->stretch};
  if (spec.weight) {
    if (!std::isfinite(*spec.weight) || *spec.weight < 1 || *spec.weight > 1000) return invalid("weight is between 1 and 1000");
    font.weight = *spec.weight;
  }
  if (spec.stretch) {
    if (!std::isfinite(*spec.stretch) || *spec.stretch < 1 || *spec.stretch > 1000 || std::floor(*spec.stretch) != *spec.stretch)
      return invalid("stretch is an integer between 1 and 1000");
    font.stretch = static_cast<std::uint16_t>(*spec.stretch);
  }
  return std::nullopt;
}
}  // namespace

TextEditReceipt AutomationCommands::edit_text(const AutomationState& expected, const TextEditRequest& request) {
  auto& session = editor_.session_;
  auto& tools = editor_.tools_;
  TextEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  const auto refused = [&](const std::string& target, const char* code) {
    receipt.refused.push_back({target, {}, code});
    return finish(LifecycleRefusal{"refused_targets", "The target cannot be edited; nothing changed"});
  };
  const auto selection = session.selection;
  const auto history = session.history_revision;
  // A Text target that is not locked (replace, style).
  const TextIntent* text{};
  Uuid id;
  if (request.kind != TextEditKind::create) {
    const auto found = nodes.find(request.target);
    if (found == nodes.end()) return refused(request.target, "not_found");
    id = found->second;
    text = document.find_text(id);
    if (!text) return refused(request.target, "not_applicable");
    if (document.effective_lock(id, LockScope::full_branch)) return refused(request.target, "locked");
  }
  // Code-point range -> UTF-8 byte offsets of the target's content.
  std::size_t first{}, last{};
  if (text && request.range) {
    const auto [start, end] = *request.range;
    if (start > end) return finish(invalid("A range has start <= end"));
    const auto from = text_code_point_offset(text->content, start), to = text_code_point_offset(text->content, end);
    if (!from || !to) return finish(LifecycleRefusal{"out_of_range", "The range is past the end of the text"});
    first = *from;
    last = *to;
  }
  // The in-place session: the call's range is the session's selection; the caller's selection is what
  // the committed step holds, and a failure cancels the session so nothing is left half-edited.
  const auto in_session = [&](const std::function<ActionResult()>& action) {
    auto result = editor_.text.begin_text_edit(id);
    if (result.ok) result = editor_.text.set_text_selection(first, last);
    if (result.ok) result = action();
    if (session.text_edit) session.selection = selection;
    if (!result.ok) {
      if (session.text_edit) (void)editor_.text.cancel_text_edit();
      return result;
    }
    return editor_.text.commit_text_edit();
  };

  ActionResult result{true, {}};
  switch (request.kind) {
    case TextEditKind::create: {
      if (auto refusal = content_refusal(request.content, false)) return finish(std::move(refusal));
      FontRequest font = tools.text_creation_font;
      if (request.font)
        if (auto refusal = creation_font(editor_.text.fonts(), *request.font, font)) return finish(std::move(refusal));
      AffineTransform to_world{};
      if (request.space == TextSpace::artboard && request.object != TextObjectKind::artistic) {
        const auto* board = document.find_artboard(session.active_artboard_id);
        if (!board) return finish(LifecycleRefusal{"operation_failed", "There is no active artboard"});
        to_world = affine_from(board->transform);
      }
      std::function<ActionResult()> create;
      if (request.object == TextObjectKind::point) {
        if (!finite(request.position)) return finish(invalid("position must be finite"));
        const auto at = transform_point(to_world, request.position);
        create = [this, at] { return editor_.creation.create_text(at); };
      } else if (request.object == TextObjectKind::area) {
        const auto& f = request.frame;
        if (!finite({f.x, f.y}) || !std::isfinite(f.width) || !std::isfinite(f.height) || f.width <= 0 || f.height <= 0)
          return finish(invalid("frame needs a finite position and a positive width and height"));
        const auto start = transform_point(to_world, {f.x, f.y});
        const auto end = transform_point(to_world, {f.x + f.width, f.y + f.height});
        create = [this, start, end] { return editor_.creation.create_area_text(start, end); };
      } else {
        const auto found = nodes.find(request.path);
        if (found == nodes.end()) return refused(request.path, "not_found");
        const auto* path = document.find_path(found->second);
        if (!path && !document.find_primitive(found->second)) return refused(request.path, "not_applicable");
        std::size_t contour{};
        if (!request.contour.empty()) {
          if (!path) return finish(invalid("Only a Curve names a contour"));
          const auto match = std::ranges::find_if(path->contours, [&](const PathContourIntent& c) { return c.id.text() == request.contour; });
          if (match == path->contours.end()) return finish(LifecycleRefusal{"unknown_contour", "The Curve has no contour " + request.contour});
          contour = static_cast<std::size_t>(match - path->contours.begin());
        }
        if (!std::isfinite(request.path_start) || request.path_start < 0 || request.path_start > 1)
          return finish(invalid("start is between 0 and 1"));
        create = [this, owner = found->second, contour, at = request.path_start] {
          return editor_.creation.create_artistic_text(owner, contour, at);
        };
      }
      // The creation font holds for this call only (an application preference, not history).
      const auto saved_font = tools.text_creation_font;
      tools.text_creation_font = font;
      result = create();
      tools.text_creation_font = saved_font;
      std::optional<Uuid> created;
      if (result.ok && session.text_edit) created = session.text_edit->owner;
      if (result.ok) result = editor_.text.replace_text_selection(request.content);
      if (result.ok) result = editor_.text.commit_text_edit();
      if (!result.ok && session.text_edit) (void)editor_.text.cancel_text_edit();  // nothing stays half-created
      if (result.ok && created) receipt.created.push_back(*created);
      break;
    }
    case TextEditKind::replace: {
      if (!request.range) return finish(invalid("A replacement names its range"));
      if (auto refusal = content_refusal(request.content, true)) return finish(std::move(refusal));
      result = in_session([&] { return editor_.text.replace_text_selection(request.content); });
      break;
    }
    case TextEditKind::style: {
      if (request.edits.empty() || request.edits.size() > kTextStyleEdits)
        return finish(LifecycleRefusal{"limit_exceeded", "Give 1 to 32 typography edits"});
      if (request.range && first == last) return finish(invalid("A typography range is not empty"));
      const auto& fonts = editor_.text.fonts();
      std::optional<std::string> family;
      std::vector<PropertyEdit> edits;
      for (const auto& [name, value] : request.edits) {
        const auto* spec = text_typography_property(name);
        if (!spec) return finish(LifecycleRefusal{"unknown_property", "Not a typography property: " + name});
        if (std::ranges::count(request.edits, name, &TextStyleEdit::first) > 1) return finish(invalid("A property is listed twice: " + name));
        PropertyValue edited = std::visit([](const auto& v) { return PropertyValue{v}; }, value);
        if (name == kTextAlignment) {
          const auto* token = std::get_if<std::string>(&value);
          const auto alignment = token ? parse_text_alignment(*token) : std::nullopt;
          if (!alignment) return finish(invalid("text.alignment is start, center or end"));
          edited = *alignment;
        } else if (!valid_text_typography_value(name, value)) {
          return finish(invalid("Invalid value for " + name));
        }
        if (name == kTextFontFamily) {
          const auto faces = faces_of(fonts, std::get<std::string>(value));
          if (faces.empty()) return finish(LifecycleRefusal{"unknown_font", "No installed font family is named " + std::get<std::string>(value)});
          family = faces.front()->family;
          edited = *family;
        }
        edits.push_back({name, std::move(edited)});
      }
      // A style must be a face of the family in effect: the edit's, else the range's first character's.
      for (auto& edit : edits) {
        if (edit.id != kTextFontStyle) continue;
        const auto effective = family ? *family : request.range ? text_font_at(*text, first).family : text->font.family;
        const auto faces = faces_of(fonts, effective);
        const auto& style = std::get<std::string>(edit.value);
        const auto match = std::ranges::find_if(faces, [&](const FontFaceInfo* f) { return same_name(f->style, style); });
        if (match == faces.end()) return finish(LifecycleRefusal{"unknown_font", effective + " has no style " + style});
        edit.value = (*match)->style;
      }
      if (request.range) {
        result = in_session([&] { return editor_.properties.set_target_properties(edits, {id}, "Set Typography"); });
        break;
      }
      // The inspector's whole-object edit; its keying follows the inspected Text, which is this call's
      // target, and the step holds the caller's selection.
      session.selection = {{id}, id, id};
      result = editor_.properties.set_target_properties(edits, {id}, "Set Typography");
      if (session.history_revision != history && !session.undo.empty())
        session.undo.back().before.selection = session.undo.back().after.selection = selection;
      session.selection = selection;
      break;
    }
  }

  if (!result.ok) {
    session.selection = selection;
    return finish(LifecycleRefusal{"operation_failed", result.message});
  }
  if (session.selection != selection) ++session.selection_intent_generation;
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
