#include "text_effector_prepare.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/text/text_bridge.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

namespace vecto::core {
namespace {
struct Slot {
  std::size_t start{}, end{};
  std::string content;
  Point pivot{};
  std::uint32_t word{UINT32_MAX}, line{};
  bool structural{};
};

std::vector<std::string> characters(std::string_view content) {
  std::vector<std::string> result;
  std::vector<std::size_t> boundaries(content.size() + 1);
  const auto count = vecto_text_grapheme_boundaries(reinterpret_cast<const std::uint8_t*>(content.data()),
      content.size(), boundaries.data(), boundaries.size());
  for (std::size_t i = 1; i < count; ++i)
    result.emplace_back(content.substr(boundaries[i - 1], boundaries[i] - boundaries[i - 1]));
  return result;
}

std::uint64_t random_bits(std::uint64_t value) {
  value += 0x9e3779b97f4a7c15ULL;
  value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
  value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
  return value ^ (value >> 31);
}

// Byte-offset lookups over one layout, built once per call instead of scanning the layout per
// slot, group or glyph. They return exactly what the linear scans returned: the first glyph or
// line in layout order whose [byte_start, byte_end) contains a byte, and the glyphs overlapping a
// byte range in layout order. Bytes past the table (none in practice) use the scans.
class LayoutBytes {
 public:
  explicit LayoutBytes(const EvaluatedTextLayout& layout) : layout_(layout) {
    std::size_t end{};
    for (const auto& glyph : layout.glyphs)
      if (glyph.byte_start < glyph.byte_end) end = std::max(end, glyph.byte_end);
    for (const auto& line : layout.lines)
      if (line.byte_start < line.byte_end) end = std::max(end, line.byte_end);
    const auto items = layout.glyphs.size() + layout.lines.size() + 1;
    size_ = std::min(end, kBytesPerItem * items);
    // Many glyphs sharing one long cluster (stacked combining marks) would make the tables
    // quadratic; keep the scans then.
    std::size_t work{};
    const auto add = [&](const auto& item) {
      const auto last = std::min(item.byte_end, size_);
      if (item.byte_start < last) work += last - item.byte_start;
    };
    std::ranges::for_each(layout.glyphs, add);
    std::ranges::for_each(layout.lines, add);
    if (work > kBytesPerItem * items) size_ = 0;
    first_glyph_ = first_containing(layout.glyphs);
    first_line_ = first_containing(layout.lines);
  }

  [[nodiscard]] const EvaluatedGlyph* glyph(std::size_t byte) const {
    if (byte >= size_) {
      const auto found = std::ranges::find_if(layout_.glyphs, [&](const auto& g) {
        return g.byte_start <= byte && g.byte_end > byte;
      });
      return found == layout_.glyphs.end() ? nullptr : &*found;
    }
    return first_glyph_[byte] == kNone ? nullptr : &layout_.glyphs[first_glyph_[byte]];
  }

  [[nodiscard]] const EvaluatedTextLine* line(std::size_t byte) const {
    if (byte >= size_) {
      const auto found = std::ranges::find_if(layout_.lines, [&](const auto& value) {
        return value.byte_start <= byte && value.byte_end > byte;
      });
      return found == layout_.lines.end() ? nullptr : &*found;
    }
    return first_line_[byte] == kNone ? nullptr : &layout_.lines[first_line_[byte]];
  }

  // Visits, in layout order, every glyph for which !(byte_end <= start || byte_start >= end).
  template <class Visit>
  void for_each_overlapping(std::size_t start, std::size_t end, Visit&& visit) {
    if (start >= end || end > size_) {
      for (const auto& glyph : layout_.glyphs)
        if (!(glyph.byte_end <= start || glyph.byte_start >= end)) visit(glyph);
      return;
    }
    if (offsets_.empty()) build_overlap_index();
    found_.clear();
    for (auto byte = start; byte < end; ++byte)
      found_.insert(found_.end(), covering_.begin() + std::ptrdiff_t(offsets_[byte]),
                    covering_.begin() + std::ptrdiff_t(offsets_[byte + 1]));
    // Empty or inverted ranges cover no byte but can still pass the overlap test.
    for (const auto index : irregular_) {
      const auto& glyph = layout_.glyphs[index];
      if (!(glyph.byte_end <= start || glyph.byte_start >= end)) found_.push_back(index);
    }
    std::ranges::sort(found_);
    found_.erase(std::unique(found_.begin(), found_.end()), found_.end());
    for (const auto index : found_) visit(layout_.glyphs[index]);
  }

 private:
  static constexpr std::uint32_t kNone = UINT32_MAX;
  static constexpr std::size_t kBytesPerItem = 64;

  template <class Items>
  std::vector<std::uint32_t> first_containing(const Items& items) const {
    std::vector<std::uint32_t> first(size_, kNone);
    for (std::size_t i = 0; i < items.size(); ++i)
      for (auto byte = items[i].byte_start; byte < std::min(items[i].byte_end, size_); ++byte)
        if (first[byte] == kNone) first[byte] = static_cast<std::uint32_t>(i);
    return first;
  }

  void build_overlap_index() {
    offsets_.assign(size_ + 1, 0);
    const auto& glyphs = layout_.glyphs;
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
      if (glyphs[i].byte_start >= glyphs[i].byte_end) {
        irregular_.push_back(static_cast<std::uint32_t>(i));
        continue;
      }
      for (auto byte = glyphs[i].byte_start; byte < std::min(glyphs[i].byte_end, size_); ++byte)
        ++offsets_[byte + 1];
    }
    for (std::size_t byte = 0; byte < size_; ++byte) offsets_[byte + 1] += offsets_[byte];
    covering_.resize(offsets_.back());
    auto next = offsets_;
    for (std::size_t i = 0; i < glyphs.size(); ++i)
      for (auto byte = glyphs[i].byte_start; byte < std::min(glyphs[i].byte_end, size_); ++byte)
        covering_[next[byte]++] = static_cast<std::uint32_t>(i);
  }

  const EvaluatedTextLayout& layout_;
  std::size_t size_{};
  std::vector<std::uint32_t> first_glyph_, first_line_;
  std::vector<std::size_t> offsets_;
  std::vector<std::uint32_t> covering_, irregular_, found_;
};

std::vector<Slot> slots_for(const TextIntent& text, const EvaluatedTextLayout& layout, const LayoutBytes& bytes) {
  auto boundaries = layout.logical_carets;
  boundaries.push_back(0); boundaries.push_back(text.content.size());
  std::ranges::sort(boundaries); boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
  std::vector<Slot> slots;
  for (std::size_t i = 1; i < boundaries.size(); ++i) {
    const auto start = boundaries[i - 1], end = boundaries[i];
    if (end > text.content.size()) continue;
    Slot slot{start, end, text.content.substr(start, end - start)};
    slot.structural = slot.content.find_first_not_of(" \t\r\n") == std::string::npos;
    if (const auto* line = bytes.line(start)) {
      slot.line = static_cast<std::uint32_t>(line - layout.lines.data());
      slot.pivot.y = line->baseline;
    }
    if (const auto* glyph = bytes.glyph(start)) {
      slot.pivot = glyph->position;
      slot.word = glyph->word_index;
    }
    slots.push_back(std::move(slot));
  }
  return slots;
}

TextTypographyValue mixed_value(const TextTypographyValue& base, const TextEffectorValue& target, double amount) {
  if (const auto* a = std::get_if<double>(&base)) {
    if (const auto* b = std::get_if<double>(&target)) return *a + (*b - *a) * amount;
  }
  return std::visit([&](const auto& v) -> TextTypographyValue {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(v)>, Color>) return base;
    else return amount >= .5 ? TextTypographyValue{v} : base;
  }, target);
}

Point reference_pivot(LayoutBytes& bytes, std::size_t start, std::size_t end, GeneratedMemberAnchor anchor) {
  Rect bounds{}; bool has_bounds{};
  Point origin{}; double left{}, right{}, baseline{}, count{};
  bytes.for_each_overlapping(start, end, [&](const EvaluatedGlyph& glyph) {
    const auto* line = bytes.line(glyph.byte_start);
    const double ascent = line ? line->ascent : 0;
    const double descent = line ? line->descent : 0;
    const auto ink = glyph.outline && !glyph.outline->bounds.empty() ? glyph.outline->bounds :
        Rect{glyph.position.x, glyph.position.y - ascent, glyph.advance, ascent + descent};
    if (!ink.empty()) { bounds = has_bounds ? united(bounds, ink) : ink; has_bounds = true; }
    if (count == 0) { origin = glyph.position; left = glyph.position.x; right = left + glyph.advance; }
    left = std::min(left, glyph.position.x); right = std::max(right, glyph.position.x + glyph.advance);
    baseline += line ? line->baseline : glyph.position.y; ++count;
  });
  if (count == 0 || anchor == GeneratedMemberAnchor::pivot) return origin;
  if (anchor == GeneratedMemberAnchor::baseline) return {(left + right) * .5, baseline / count};
  // Bounds anchors follow the shared three-by-three enum order.
  const auto index = static_cast<unsigned>(anchor) - static_cast<unsigned>(GeneratedMemberAnchor::top_left);
  return {bounds.x + bounds.width * (index % 3) * .5, bounds.y + bounds.height * (index / 3) * .5};
}
} // namespace

TextEffectorPreparation prepare_text_effectors(const EvalContext& eval, const Document& doc, const TextIntent& source,
    const EvaluatedTextLayout& reference, AffineTransform world_inverse, double seconds) {
  TextEffectorPreparation result; result.text = source;
  LayoutBytes bytes(reference);
  auto slots = slots_for(source, reference, bytes);
  for (const auto& assignment : source.effectors) {
    const auto* e = doc.find_effector(assignment.effector_id);
    if (!e || e->kind != EffectorKind::text || !e->enabled || assignment.strength == 0) continue;
    struct Output {
      const TextEffectorProperty* spec;
      const TextTypographyProperty* typography;
      TextEffectorValue target;
    };
    std::vector<Output> outputs;
    for (const auto& spec : text_effector_properties())
      if (!spec.typography.empty() && text_effector_switch(*e, "enable." + spec.typography))
        if (const auto* typography = text_typography_property(spec.typography))
          outputs.push_back({&spec, typography, *text_effector_value(*e, spec.id)});
    const auto mode = text_effector_mode(*e, "content.mode");
    const bool reveal = text_effector_switch(*e, "reveal.enabled");
    const bool caret = text_effector_switch(*e, "caret.enabled");
    const auto fields = prepare_field_stack_sampler(eval, doc, world_inverse, e->fields);
    // Frame and path parameters have object scope: a partial source selection cannot widen them.
    if (text_effector_selected(source, *e, 0, source.content.size())) {
      const auto number = [&](std::string_view property, double& target) {
        if (!text_effector_switch(*e, "enable." + std::string(property))) return;
        const auto id = "effector.text.output." + std::string(property);
        const double weight = std::clamp(assignment.strength * fields.evaluate(1, {}, 0,
            {nullptr, 0, &source.id, {}, 0, {}, TextSourceRange{0, source.content.size()}}, {0, 1}, id).weighted(), 0.0, 1.0);
        target += (std::get<double>(*text_effector_value(*e, id)) - target) * weight;
      };
      if (result.text.layout_mode == TextLayoutMode::area) {
        number(kTextFrameWidth, result.text.frame_width); number(kTextFrameHeight, result.text.frame_height);
      }
      if (result.text.path_binding) {
        number(kTextPathStart, result.text.path_binding->start); number(kTextPathEnd, result.text.path_binding->end);
        number(kTextPathNormalOffset, result.text.path_binding->normal_offset);
        result.text.path_binding->end = std::max(result.text.path_binding->start, result.text.path_binding->end);
      }
    }
    if (outputs.empty() && mode == "off" && !reveal && !caret) continue;
    std::map<std::uint32_t, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < slots.size(); ++i) {
      if (assignment.text_grouping == TextEffectorGrouping::line && slots[i].content.find_first_not_of("\r\n") == std::string::npos) continue;
      const auto key = assignment.text_grouping == TextEffectorGrouping::line ? slots[i].line :
          assignment.text_grouping == TextEffectorGrouping::word ? slots[i].word : static_cast<std::uint32_t>(i);
      if (key != UINT32_MAX) groups[key].push_back(i);
    }
    std::vector<double> weights(slots.size()), reveal_weights(slots.size());
    std::set<std::tuple<std::string, std::size_t, std::size_t>> paragraphs;
    struct Edit { std::string_view property; TextTypographyValue value; std::size_t start, end; };
    std::vector<Edit> edits;
    std::size_t group_index{};
    for (const auto& [key, indices] : groups) {
      (void)key;
      const auto& first = slots[indices.front()]; const auto& last = slots[indices.back()];
      const auto ordinal = static_cast<std::uint32_t>(group_index++);
      if (!text_effector_selected(source, *e, first.start, last.end)) continue;
      const auto pivot = e->fields.empty() ? Point{} :
          reference_pivot(bytes, first.start, last.end, assignment.member_anchor);
      const auto amount = [&](std::string_view property) {
        return std::clamp(assignment.strength * fields.evaluate(1, pivot, ordinal,
            {nullptr, 0, &source.id, {}, 0, {}, TextSourceRange{first.start, last.end}},
            {ordinal, static_cast<std::uint32_t>(groups.size())}, property).weighted(), 0.0, 1.0);
      };
      const double content_weight = mode == "off" ? 0 : amount("effector.text.content.amount");
      const double reveal_weight = reveal || caret ? amount("effector.text.reveal.progress") : 0;
      for (const auto i : indices) { weights[i] = content_weight; reveal_weights[i] = reveal_weight; }
      for (const auto& output : outputs) {
        const auto& spec = *output.spec;
        const auto weight = amount(spec.id);
        if (weight == 0) continue;
        const auto* typography = output.typography;
        for (const auto i : indices) {
          const auto& slot = slots[i];
          auto range = std::pair{slot.start, slot.end};
          if (typography->paragraph) {
            range = text_paragraph_range(source, slot.start, slot.end);
            if (!text_effector_selected(source, *e, range.first, range.second)) continue;
            if (!paragraphs.emplace(spec.typography, range.first, range.second).second) continue;
          }
          auto value = mixed_value(text_typography_value(result.text, spec.typography, slot.start), output.target, weight);
          if (spec.typography == kTextFontStretch) value = std::round(std::get<double>(value));
          // Manual pair adjustment is an output, independent of the source kerning mode.
          if (spec.typography == "text.kerning_adjustment")
            edits.push_back({"text.kerning", std::string("manual"), range.first, range.second});
          edits.push_back({spec.typography, std::move(value), range.first, range.second});
        }
      }
    }
    // Resolve against the incoming typography, then apply contiguous equal runs once.
    // Rebuilding/validating the entire rich text for every character made scrubs quadratic.
    std::ranges::sort(edits, [](const Edit& a, const Edit& b) {
      return std::tie(a.property, a.start) < std::tie(b.property, b.start);
    });
    for (std::size_t i = 0; i < edits.size();) {
      auto edit = std::move(edits[i++]);
      while (i < edits.size() && edits[i].property == edit.property &&
          edits[i].start == edit.end && edits[i].value == edit.value) edit.end = edits[i++].end;
      (void)set_text_typography_value(result.text, edit.property, edit.value, std::pair{edit.start, edit.end});
    }
    auto pattern = text_effector_mode(*e, "content.pattern");
    if (mode == "random") {
      const auto pool = text_effector_mode(*e, "content.pool");
      pattern = pool == "letters" ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz" : pool == "numbers" ? "0123456789" :
          pool == "symbols" ? "!@#$%&*+-=?" : pool == "custom" ? text_effector_mode(*e, "content.custom") : "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    }
    const auto replacements = characters(pattern);
    std::vector<std::size_t> selected;
    for (std::size_t i = 0; i < slots.size(); ++i)
      if (!slots[i].structural && reveal_weights[i] > 0) selected.push_back(i);
    TextEffectorReveal decision{e->id};
    decision.complete = reveal;
    std::vector<bool> resolved(slots.size());
    for (std::size_t ordinal = 0; ordinal < selected.size(); ++ordinal) {
      const auto i = selected[ordinal]; const auto& slot = slots[i];
      resolved[i] = text_effector_number(*e, "reveal.progress") * reveal_weights[i] * selected.size() + 1e-9 >= ordinal + 1;
      if (!resolved[i]) {
        decision.complete = false;
        if (!decision.caret) decision.caret = slot.start;
        if (reveal && text_effector_mode(*e, "reveal.unresolved") == "hidden") decision.hidden.push_back({slot.start, slot.end});
      }
    }
    if (!selected.empty()) {
      if (!decision.caret) decision.caret = slots[selected.back()].end;
      if (text_effector_mode(*e, "caret.position_mode") == "explicit") {
        const auto index = std::min(selected.size(), static_cast<std::size_t>(text_effector_number(*e, "caret.position")));
        decision.caret = index == selected.size() ? slots[selected.back()].end : slots[selected[index]].start;
      }
    }
    if (!caret) decision.caret.reset();
    result.reveals.push_back(std::move(decision));
    const auto tick = static_cast<std::int64_t>(std::floor(seconds * text_effector_number(*e, "content.rate") + text_effector_number(*e, "content.phase")));
    const auto seed = static_cast<std::uint64_t>(text_effector_number(*e, "content.seed"));
    const bool randomize = mode == "random" || text_effector_switch(*e, "content.randomize");
    const double coverage_amount = text_effector_number(*e, "content.amount");
    const bool keep_slots = text_effector_mode(*e, "layout.replacement") == "slots";
    std::size_t selected_index{};
    for (std::size_t i = 0; i < slots.size(); ++i) {
      auto& slot = slots[i];
      const auto index = !slot.structural && weights[i] > 0 ? selected_index++ : 0;
      if (reveal && resolved[i]) { slot.content = source.content.substr(slot.start, slot.end - slot.start); continue; }
      if (slot.structural || weights[i] <= 0) continue;
      if (mode == "off" || replacements.empty()) continue;
      const auto bits = random_bits(seed ^ random_bits(i) ^ random_bits(static_cast<std::uint64_t>(tick)));
      const auto coverage = static_cast<double>(random_bits(seed ^ random_bits(i + 1)) >> 11) / 9007199254740992.0;
      if (coverage >= coverage_amount * weights[i]) continue;
      slot.content = replacements[randomize ? bits % replacements.size() : index % replacements.size()];
      result.keep_slots |= keep_slots;
    }
  }
  if (std::ranges::all_of(slots, [&](const auto& slot) {
        return std::string_view(source.content).substr(slot.start, slot.end - slot.start) == slot.content;
      })) return result;
  const auto styles = result.text.spans;
  result.text.content.clear(); result.text.spans.clear();
  for (const auto& slot : slots) {
    const auto start = result.text.content.size();
    result.text.content += slot.content;
    const auto end = result.text.content.size();
    result.starts.insert(result.starts.end(), slot.content.size(), slot.start);
    result.ends.insert(result.ends.end(), slot.content.size(), slot.end);
    for (const auto& span : styles) if (span.start <= slot.start && span.end > slot.start)
      result.text.spans.push_back({start, end, span.style});
  }
  result.starts.push_back(source.content.size()); result.ends.push_back(source.content.size());
  result.text.spans = normalize_text_spans(std::move(result.text.spans), result.text);
  return result;
}

std::shared_ptr<const EvaluatedTextLayout> map_text_effector_layout(const TextEffectorPreparation& prepared,
    const EvaluatedTextLayout& source, const EvaluatedTextLayout& shaped) {
  auto result = std::make_shared<EvaluatedTextLayout>(shaped);
  // A frozen output worker must shape both the stable source and the effected text.
  for (const auto& font : source.fonts.blobs)
    if (std::ranges::none_of(result->fonts.blobs, [&](const auto& existing) { return existing->fingerprint == font->fingerprint; }))
      result->fonts.blobs.push_back(font);
  for (const auto& alias : source.fonts.family_aliases)
    if (std::ranges::find(result->fonts.family_aliases, alias) == result->fonts.family_aliases.end())
      result->fonts.family_aliases.push_back(alias);
  const LayoutBytes source_bytes(source);
  const auto start = [&](std::size_t i) { return prepared.starts.empty() ? i : prepared.starts[std::min(i, prepared.starts.size() - 1)]; };
  const auto end = [&](std::size_t i) { return prepared.ends.empty() ? i : i ? prepared.ends[std::min(i - 1, prepared.ends.size() - 1)] : std::size_t{}; };
  for (auto& glyph : result->glyphs) {
    glyph.byte_start = start(glyph.byte_start); glyph.byte_end = end(glyph.byte_end);
    if (const auto* original = source_bytes.glyph(glyph.byte_start)) glyph.word_index = original->word_index;
  }
  for (auto& line : result->lines) { line.byte_start = start(line.byte_start); line.byte_end = end(line.byte_end); }
  for (auto& caret : result->logical_carets) caret = start(caret);
  for (auto& caret : result->visual_carets) caret = start(caret);
  result->logical_carets.erase(std::unique(result->logical_carets.begin(), result->logical_carets.end()), result->logical_carets.end());
  result->visual_carets.erase(std::unique(result->visual_carets.begin(), result->visual_carets.end()), result->visual_carets.end());
  if (prepared.keep_slots) {
    std::map<std::size_t, Point> deltas;
    for (auto& glyph : result->glyphs) {
      auto delta = deltas.find(glyph.byte_start);
      if (delta == deltas.end()) {
        const auto* reference = source_bytes.glyph(glyph.byte_start);
        if (!reference) continue;
        const auto first = std::ranges::lower_bound(source.logical_carets, reference->byte_start);
        const auto last = std::ranges::lower_bound(source.logical_carets, reference->byte_end);
        const auto at = std::ranges::lower_bound(source.logical_carets, glyph.byte_start);
        const double fraction = last > first ? double(at - first) / double(last - first) : 0;
        const double offset = reference->advance * (reference->rtl ? -fraction : fraction);
        delta = deltas.emplace(glyph.byte_start, Point{reference->position.x + offset - glyph.position.x, reference->position.y - glyph.position.y}).first;
      }
      AffineTransform shift; shift.tx = delta->second.x; shift.ty = delta->second.y;
      glyph.outline = transform_canonical_path(glyph.outline, shift);
      glyph.position = transform_point(shift, glyph.position);
    }
    result->lines = source.lines;
  }
  return result;
}

} // namespace vecto::core
