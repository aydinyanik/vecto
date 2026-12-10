#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <cctype>
#include <tuple>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::string folded(std::string_view value) {
  std::string result(value);
  std::ranges::transform(result, result.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return result;
}

}  // namespace

const std::optional<TextEditState>& SessionCommands::text_edit() const noexcept { return editor_.session_.text_edit; }
#include "text_selection_editor.inc"
const std::vector<FontFaceInfo>& TextCommands::fonts() const noexcept { return editor_.tools_.fonts; }

FontBrowserResult TextCommands::search_fonts(std::string_view query) const {
  FontBrowserResult result; result.query = std::string(query); result.status = editor_.tools_.font_status;
  if (editor_.tools_.font_status == FontBrowserStatus::loading) return result;
  if (editor_.tools_.font_status == FontBrowserStatus::error) {
    result.message = editor_.tools_.font_error; result.manual_entry_available = true; return result;
  }
  const auto needle = folded(query);
  for (const auto& face : editor_.tools_.fonts) {
    if (needle.empty() || folded(face.family).find(needle) != std::string::npos ||
        folded(face.style).find(needle) != std::string::npos) result.faces.push_back(face);
  }
  if (result.faces.empty()) result.status = FontBrowserStatus::no_results;
  return result;
}

ActionResult TextCommands::set_text_creation_font(FontRequest font) {
  if (font.family.empty() || font.style.empty() || !valid_utf8(font.family) ||
      !valid_utf8(font.style) || font.weight < 1 || font.weight > 1000 ||
      font.stretch < 1 || font.stretch > 1000)
    return failure("invalid text creation font");
  editor_.tools_.text_creation_font = std::move(font);
  return success();
}

ActionResult CreationCommands::create_text(Point world_position) {
  if (!editor_.session_.document_open) return failure("cannot create text in a closed document");
  if (editor_.session_.transaction || editor_.session_.text_edit) return failure("finish the active edit before creating text");
  if (!is_finite(world_position.x) || !is_finite(world_position.y))
    return failure("text origin must be finite");
  const auto before = editor_.snapshot();
  auto target = editor_.perspective.drawing_target();
  DrawingLayerCommands::VectorCelSlot slot;
  if (target)  // on a Drawing Layer: the shown cel, a new cel or a cel taking a Group
    if (const auto prepared = editor_.drawing_layers.prepare_vector_target(editor_.session_.document, *target, slot); !prepared.ok) return prepared;
  const auto local = target ? editor_.perspective.target_local_point(*target, world_position) : std::nullopt;
  if (!target || !local) { editor_.session_.document = before.document; return failure("active drawing plane is unavailable"); }
  TransformIntent transform; transform.position = *local;
  const auto id = editor_.session_.document.create_text(*target, transform);
  const auto* source = editor_.session_.document.find_text(id);
  if (id.text().empty() || !source) return failure("text creation target is unavailable");
  auto point = *source;
  if (const auto placed = editor_.drawing_layers.place_vector_drawing(editor_.session_.document, id, slot); !placed.ok) {
    editor_.session_.document = before.document;
    return placed;
  }
  point.font = editor_.tools_.text_creation_font;
  if (!editor_.session_.document.replace_text(id, std::move(point))) {
    editor_.restore(before);
    return failure("text creation font is invalid");
  }
  editor_.session_.selection = {{id}, id, id};
  editor_.session_.text_edit_start = before;
  editor_.session_.text_edit = TextEditState{id, 0, 0, {}, {}, true};
  editor_.evaluate();
  return success();
}

ActionResult CreationCommands::create_artistic_text(const Uuid& path_id,
                                                    std::size_t contour,
                                                    double normalized_start) {
  if (!editor_.session_.document_open)
    return failure("cannot create Artistic Text in a closed document");
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit before creating Artistic Text");
  const auto* path = editor_.session_.document.find_path(path_id);
  const auto* primitive = editor_.session_.document.find_primitive(path_id);
  const auto* board = (path || primitive)
      ? editor_.session_.document.owning_artboard(path_id) : nullptr;
  const bool path_contour = path && contour < path->contours.size() &&
      !path->contours[contour].segments.empty();
  const bool parametric_contour = primitive && contour == 0;
  if (!board || (!path_contour && !parametric_contour))
    return failure(
        "Artistic Text requires a Curve or non-empty parametric shape");
  if (!is_finite(normalized_start))
    return failure("Artistic Text start point must be finite");

  const auto before = editor_.snapshot();
  const auto parent = editor_.session_.document.parent_of(path_id);
  const auto* siblings = parent ? editor_.session_.document.children_of(*parent) : &board->children;
  const auto id = editor_.session_.document.create_text(
      {board->id, parent, siblings->size()}, TransformIntent{});
  const auto* source = editor_.session_.document.find_text(id);
  if (id.text().empty() || !source)
    return failure("Artistic Text creation target is unavailable");
  auto artistic = *source;
  artistic.name = "Artistic Text";
  artistic.font = editor_.tools_.text_creation_font;
  const double clicked = std::clamp(normalized_start, 0.0, 1.0);
  constexpr double initial_span = 0.5;
  const bool reverse = clicked > 1.0 - initial_span;
  const double start = reverse ? std::max(0.0, clicked - initial_span)
                               : clicked;
  const double end = reverse ? clicked
                             : std::min(1.0, clicked + initial_span);
  artistic.path_binding = ArtisticTextPathIntent{
      path_id, contour, start, end, 0.0, reverse, false};
  if (!editor_.session_.document.replace_text(id, std::move(artistic))) {
    (void)editor_.session_.document.erase_nodes({id});
    return failure("Artistic Text curve binding is invalid");
  }
  editor_.session_.active_artboard_id = board->id;
  editor_.session_.selection = {{id}, id, id};
  editor_.session_.text_edit_start = before;
  editor_.session_.text_edit = TextEditState{id, 0, 0, {}, {}, true};
  editor_.evaluate();
  return success();
}

ActionResult CreationCommands::update_artistic_text_range(
    const Uuid& id, double start, double end,
    std::optional<bool> flip_direction, std::optional<std::size_t> contour,
    std::optional<double> normal_offset) {
  if (!editor_.session_.text_edit || editor_.session_.text_edit->owner != id)
    return failure("Artistic Text range edit requires its active text session");
  const auto* source = editor_.session_.document.find_text(id);
  if (!source || !source->path_binding)
    return failure("Artistic Text range target is unavailable");
  if (!is_finite(start) || !is_finite(end) || start < 0.0 || start > 1.0 ||
      end < 0.0 || end > 1.0 || std::abs(start - end) <= 1.0e-9 ||
      (normal_offset && !is_finite(*normal_offset)))
    return failure("Artistic Text range endpoints must be distinct values in 0..1");
  if (!editor_.session_.text_edit->new_creation) {
    const auto* sampled = editor_.session.evaluated_document().find_text(id);
    if (!sampled || !sampled->path_binding)
      return failure("Artistic Text sampled range is unavailable");
    const auto& current = *sampled->path_binding;
    std::vector<PropertyEdit> edits;
    if (start != current.start) edits.push_back({std::string(kTextPathStart), start});
    if (end != current.end) edits.push_back({std::string(kTextPathEnd), end});
    if (flip_direction && *flip_direction != current.flip_direction)
      edits.push_back({std::string(kTextPathFlipDirection), *flip_direction});
    if (contour && *contour != current.contour)
      edits.push_back({std::string(kTextPathContour), static_cast<double>(*contour)});
    if (normal_offset && *normal_offset != current.normal_offset)
      edits.push_back({std::string(kTextPathNormalOffset), *normal_offset});
    return edits.empty() ? success() : editor_.apply_edits(edits, {id});
  }
  auto replacement = *source;
  replacement.path_binding->start = start;
  replacement.path_binding->end = end;
  if (flip_direction)
    replacement.path_binding->flip_direction = *flip_direction;
  if (contour) replacement.path_binding->contour = *contour;
  if (normal_offset)
    replacement.path_binding->normal_offset = *normal_offset;
  if (!editor_.session_.document.replace_text(id, std::move(replacement)))
    return failure("Artistic Text range edit was rejected");
  editor_.evaluate();
  return success();
}

ActionResult CreationCommands::create_area_text(Point world_start, Point world_end) {
  if (!editor_.session_.document_open) return failure("cannot create text in a closed document");
  if (editor_.session_.transaction || editor_.session_.text_edit) return failure("finish the active edit before creating text");
  if (!is_finite(world_start.x) || !is_finite(world_start.y) ||
      !is_finite(world_end.x) || !is_finite(world_end.y)) {
    return failure("text frame endpoints must be finite");
  }
  const auto before = editor_.snapshot();
  auto target = editor_.perspective.drawing_target();
  DrawingLayerCommands::VectorCelSlot slot;
  if (target)  // on a Drawing Layer: the shown cel, a new cel or a cel taking a Group
    if (const auto prepared = editor_.drawing_layers.prepare_vector_target(editor_.session_.document, *target, slot); !prepared.ok) return prepared;
  const auto start = target ? editor_.perspective.target_local_point(*target, world_start) : std::nullopt;
  const auto end = target ? editor_.perspective.target_local_point(*target, world_end) : std::nullopt;
  if (!target || !start || !end) { editor_.session_.document = before.document; return failure("active drawing plane is unavailable"); }
  const auto local_start = *start;
  const auto local_end = *end;
  const double left = std::min(local_start.x, local_end.x);
  const double top = std::min(local_start.y, local_end.y);
  const double frame_width = std::abs(local_end.x - local_start.x);
  const double frame_height = std::abs(local_end.y - local_start.y);
  if (frame_width <= 0.0 || frame_height <= 0.0) {
    return failure("area text frame dimensions must be positive");
  }
  TransformIntent transform;
  transform.position = {left, top};
  const auto id = editor_.session_.document.create_text(*target, transform);
  const auto* source = editor_.session_.document.find_text(id);
  if (id.text().empty() || !source) return failure("text creation target is unavailable");
  auto area = *source;
  if (const auto placed = editor_.drawing_layers.place_vector_drawing(editor_.session_.document, id, slot); !placed.ok) {
    editor_.session_.document = before.document;
    return placed;
  }
  area.font = editor_.tools_.text_creation_font;
  area.layout_mode = TextLayoutMode::area;
  area.frame_width = frame_width;
  area.frame_height = frame_height;
  if (!editor_.session_.document.replace_text(id, std::move(area))) {
    (void)editor_.session_.document.erase_nodes({id});
    return failure("area text frame intent is invalid");
  }
  editor_.session_.selection = {{id}, id, id};
  editor_.session_.text_edit_start = before;
  editor_.session_.text_edit = TextEditState{id, 0, 0, {}, {}, true};
  editor_.evaluate();
  return success();
}

ActionResult TextCommands::begin_text_edit(const Uuid& id) {
  if (editor_.session_.transaction || editor_.session_.text_edit) return failure("another edit is active");
  const auto* text = editor_.session_.document.find_text(id);
  if (!text) return failure("text edit requires an authoritative Text node");
  editor_.session_.text_edit_start = editor_.snapshot();
  editor_.session_.text_edit = TextEditState{id, text->content.size(), text->content.size(), {}, {}, false};
  editor_.session_.selection = {{id}, id, id};
  return success();
}

ActionResult TextCommands::set_text_selection(std::size_t anchor, std::size_t caret) {
  if (!editor_.session_.text_edit) return failure("text selection requires an active text edit");
  const auto* text = editor_.session_.document.find_text(editor_.session_.text_edit->owner);
  if (!text || !utf8_boundary(text->content, anchor) || !utf8_boundary(text->content, caret))
    return failure("text selection endpoints must be UTF-8 boundaries");
  if (editor_.session_.text_edit->anchor != anchor || editor_.session_.text_edit->caret != caret) editor_.session_.text_edit->typing = {};
  editor_.session_.text_edit->anchor = anchor; editor_.session_.text_edit->caret = caret; return success();
}

ActionResult TextCommands::replace_text_selection(std::string_view utf8) {
  if (!editor_.session_.text_edit) return failure("replacement requires an active text edit");
  if (!editor_.session_.text_edit->composition.empty()) return failure("commit or cancel IME composition first");
  const auto* source = editor_.session_.document.find_text(editor_.session_.text_edit->owner);
  if (!source) return failure("text edit owner is unavailable");
  auto replacement = *source;
  const auto start = editor_.session_.text_edit->selection_start(), end = editor_.session_.text_edit->selection_end();
  const auto owner = replacement.id;
  if (!replace_text_range(replacement, start, end, utf8, editor_.session_.text_edit->typing) ||
      !editor_.session_.document.replace_text(owner, std::move(replacement)))
    return failure("text replacement is not valid UTF-8 intent");
  editor_.session_.text_edit->anchor = editor_.session_.text_edit->caret = start + utf8.size(); editor_.evaluate(); return success();
}

ActionResult TextCommands::delete_text_backward() {
  if (!editor_.session_.text_edit) return failure("delete requires an active text edit");
  if (editor_.session_.text_edit->selection_start() != editor_.session_.text_edit->selection_end()) return replace_text_selection({});
  if (editor_.session_.text_edit->caret == 0) return success();
  const auto caret = editor_.session_.text_edit->caret;
  const auto moved = move_text_caret(false, false, true);
  if (!moved.ok) return moved;
  editor_.session_.text_edit->caret = caret;
  return replace_text_selection({});
}

ActionResult TextCommands::move_text_caret(bool forward, bool visual, bool extend) {
  if (!editor_.session_.text_edit) return failure("caret movement requires an active text edit");
  const DrawItem* item{};
  for (const auto& candidate : editor_.evaluation_.evaluator().scene().items) {
    if (candidate.source == editor_.session_.text_edit->owner && candidate.text_layout) { item = &candidate; break; }
  }
  if (!item) return failure("evaluated caret map is unavailable");
  const auto& carets = visual ? item->text_layout->visual_carets : item->text_layout->logical_carets;
  if (carets.empty()) return success();
  const auto current = editor_.session_.text_edit->caret;
  auto found = std::ranges::find(carets, current);
  std::size_t next = current;
  if (forward) {
    if (found != carets.end() && std::next(found) != carets.end()) next = *std::next(found);
  } else if (found != carets.end() && found != carets.begin()) next = *std::prev(found);
  return set_text_selection(extend ? editor_.session_.text_edit->anchor : next, next);
}

ActionResult TextCommands::update_ime_composition(std::string utf8) {
  if (!editor_.session_.text_edit) return failure("IME composition requires an active text edit");
  if (!valid_utf8(utf8)) return failure("IME composition must be UTF-8");
  editor_.session_.text_edit->composition = std::move(utf8); return success();
}

ActionResult TextCommands::commit_ime_composition() {
  if (!editor_.session_.text_edit) return failure("IME composition requires an active text edit");
  if (editor_.session_.text_edit->composition.empty()) return success();
  return commit_ime_composition(editor_.session_.text_edit->composition, editor_.session_.text_edit->selection_start(),
                                editor_.session_.text_edit->selection_end());
}

ActionResult TextCommands::commit_ime_composition(std::string_view committed_utf8,
                                                  std::size_t start, std::size_t end) {
  if (!editor_.session_.text_edit) return failure("IME composition requires an active text edit");
  const auto* source = editor_.session_.document.find_text(editor_.session_.text_edit->owner);
  if (!source || start > end || !utf8_boundary(source->content, start) ||
      !utf8_boundary(source->content, end) || !valid_utf8(committed_utf8)) {
    return failure("IME commit range and text must be valid UTF-8 intent");
  }
  auto replacement = *source;
  const auto owner = replacement.id;
  if (!replace_text_range(replacement, start, end, committed_utf8, editor_.session_.text_edit->typing) ||
      !editor_.session_.document.replace_text(owner, std::move(replacement))) {
    return failure("IME commit could not update authoritative text");
  }
  editor_.session_.text_edit->composition.clear();
  editor_.session_.text_edit->anchor = editor_.session_.text_edit->caret = start + committed_utf8.size();
  editor_.evaluate();
  return success();
}

ActionResult TextCommands::cancel_ime_composition() {
  if (!editor_.session_.text_edit) return failure("IME composition requires an active text edit");
  editor_.session_.text_edit->composition.clear(); return success();
}

ActionResult TextCommands::commit_text_edit() {
  if (!editor_.session_.text_edit || !editor_.session_.text_edit_start) return failure("no text edit is active");
  if (!editor_.session_.text_edit->composition.empty()) {
    const auto committed = commit_ime_composition(); if (!committed.ok) return committed;
  }
  auto before = std::move(*editor_.session_.text_edit_start);
  editor_.session_.text_edit.reset(); editor_.session_.text_edit_start.reset();
  if (!(before.document == editor_.session_.document) || !(before.selection == editor_.session_.selection))
    editor_.push_history("Edit Text", std::move(before));
  return success();
}

ActionResult TextCommands::cancel_text_edit() {
  if (!editor_.session_.text_edit || !editor_.session_.text_edit_start) return failure("no text edit is active");
  auto before = std::move(*editor_.session_.text_edit_start);
  editor_.session_.text_edit.reset(); editor_.session_.text_edit_start.reset(); editor_.restore(before); return success();
}

ActionResult TextCommands::set_typing_attributes(TextStyleOverride attributes) {
  if (!editor_.session_.text_edit) return failure("typing attributes require an active text edit");
  editor_.session_.text_edit->typing = std::move(attributes); return success();
}

void TextCommands::begin_font_refresh() { editor_.tools_.font_status = FontBrowserStatus::loading; }

void TextCommands::finish_font_refresh(std::vector<FontFaceInfo> faces) {
  const auto previous_fonts = editor_.tools_.fonts;
  std::ranges::sort(faces, [](const auto& left, const auto& right) {
    return std::tie(left.family, left.style, left.weight, left.stretch) <
           std::tie(right.family, right.style, right.weight, right.stretch);
  });
  std::vector<FontFaceInfo> merged{{"Noto Sans", "Regular", 400, 100, 1},
                                   {"Noto Sans Arabic", "Regular", 400, 100, 2}};
  for (auto& face : faces) {
    const bool known = std::ranges::any_of(merged, [&](const auto& item) {
      return folded(item.family) == folded(face.family) && folded(item.style) == folded(face.style) &&
             item.weight == face.weight && item.stretch == face.stretch;
    });
    if (!known) merged.push_back(std::move(face));
  }
  editor_.tools_.fonts = std::move(merged); editor_.tools_.font_status = FontBrowserStatus::ready; editor_.tools_.font_error.clear();
  std::vector<std::string> families;
  for (const auto& face : editor_.tools_.fonts) {
    if (std::ranges::find(families, face.family) == families.end()) families.push_back(face.family);
  }
  const auto resolution_changed = [&](std::string_view family) {
    const auto collect = [&](const std::vector<FontFaceInfo>& source) {
      std::vector<FontFaceInfo> matches;
      for (const auto& face : source) if (folded(face.family) == folded(family)) matches.push_back(face);
      return matches;
    };
    return collect(previous_fonts) != collect(editor_.tools_.fonts);
  };
  std::vector<Uuid> affected;
  for (const auto& text : editor_.session_.document.texts()) {
    bool changed = resolution_changed(text.font.family);
    for (const auto& span : text.spans) {
      changed |= span.style.font && span.style.font->family && resolution_changed(*span.style.font->family);
    }
    if (changed) affected.push_back(text.id);
  }
  editor_.evaluation_.evaluator().refresh_fonts(++editor_.tools_.font_generation, std::move(families), std::move(affected)); editor_.evaluate();
}

void TextCommands::fail_font_refresh(std::string message) {
  editor_.tools_.font_status = FontBrowserStatus::error; editor_.tools_.font_error = std::move(message);
}


const FontRequest& TextCommands::text_creation_font() const noexcept { return editor_.tools_.text_creation_font; }

}  // namespace vecto::core
