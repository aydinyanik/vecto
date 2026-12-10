// Disposable member layout, reveal, and document-time caret geometry.
bool selected_group(const TextIntent& text, const EffectorIntent& effector,
                    const std::vector<TextMember>& members, const MemberGroup& group) {
  std::size_t start = text.content.size(), end{};
  for (const auto i : group.members) { start = std::min(start, members[i].byte_start); end = std::max(end, members[i].byte_end); }
  return text_effector_selected(text, effector, start, end);
}

void respond_text_lines(const TextIntent& text, const EffectorIntent& effector,
                        const EvaluatedTextLayout& reference, std::vector<TextMember>& members) {
  const auto mode = text_effector_mode(effector, "layout.lines");
  if (mode == "independent" || reference.lines.empty()) return;
  const auto groups = groups_for(members, TextEffectorGrouping::line);
  if (groups.empty()) return;
  struct Line { const MemberGroup* group; Rect bounds; double gap{}, height{}; bool changed{}; };
  std::vector<Line> lines;
  double original_bottom{}, top{}, gap_sum{}, changed_height{}, remaining_height{};
  for (const auto& group : groups) {
    const auto index = members[group.members.front()].line_index;
    if (index >= reference.lines.size()) continue;
    const auto& source = reference.lines[index];
    Rect bounds{}; bool has_bounds{};
    for (const auto i : group.members) {
      include_bounds(members[i].fallback_bounds, bounds, has_bounds);
      if (members[i].path) include_bounds(members[i].path->bounds, bounds, has_bounds);
    }
    const double source_top = source.baseline - source.ascent;
    const double gap = lines.empty() ? 0.0 : std::max(0.0, source_top - original_bottom);
    if (lines.empty()) top = source_top;
    original_bottom = source.baseline + source.descent;
    const auto height = std::max(1e-6, bounds.height);
    const bool changed = std::abs(height - source.ascent - source.descent) > 1e-4;
    lines.push_back({&group, bounds, gap, height, changed});
    gap_sum += gap;
    (changed ? changed_height : remaining_height) += height;
  }
  if (lines.empty()) return;
  double unaffected_scale = 1, all_scale = 1;
  if (mode == "fixed-height") {
    const double target = text.layout_mode == TextLayoutMode::area && text.frame_height > 0 ? text.frame_height : original_bottom - top;
    const double available = std::max(1e-6, target - gap_sum);
    if (remaining_height > 0 && changed_height < available)
      unaffected_scale = (available - changed_height) / remaining_height;
    else all_scale = available / std::max(1e-6, changed_height + remaining_height);
  }
  double y = top;
  for (const auto& line : lines) {
    y += line.gap;
    const double scale = all_scale * (line.changed ? 1.0 : unaffected_scale);
    AffineTransform transform; transform.d = scale; transform.ty = y - line.bounds.y * scale;
    for (const auto i : line.group->members) transform_member(members[i], transform);
    y += line.height * scale;
  }
}

struct TextCaretRequest { const EffectorIntent* effector; std::size_t byte{}; bool complete{}; };

Color blend_text_color(Color base, Color target, double weight) {
  base = color_in_space(base, ColorSpace::linear_srgb); target = color_in_space(target, ColorSpace::linear_srgb);
  return {base.red + (target.red - base.red) * weight, base.green + (target.green - base.green) * weight,
      base.blue + (target.blue - base.blue) * weight, base.alpha + (target.alpha - base.alpha) * weight, ColorSpace::linear_srgb};
}

void text_member_appearance(const EvalContext& eval, const TextIntent& text, const EffectorIntent& effector, const EffectorAssignment& assignment,
    std::vector<TextMember>& members, const std::vector<MemberGroup>& groups, AffineTransform inverse,
    const Document& document) {
  const auto fields = prepare_field_stack_sampler(eval, document, inverse, effector.fields);
  for (std::size_t index = 0; index < groups.size(); ++index) {
    const auto& group = groups[index];
    if (!selected_group(text, effector, members, group)) continue;
    const auto pivot = group_pivot(members, group, assignment.member_anchor);
    TextSourceRange range{SIZE_MAX, 0};
    for (const auto i : group.members) { range.start = std::min(range.start, members[i].byte_start); range.end = std::max(range.end, members[i].byte_end); }
    for (const auto name : {"fill.color", "stroke.color", "stroke.width"}) {
      if (!text_effector_switch(effector, "enable." + std::string(name))) continue;
      const auto property = "effector.text.output." + std::string(name);
      const auto weight = std::clamp(assignment.strength * fields.evaluate(1, pivot, static_cast<std::uint32_t>(index),
          {nullptr, 0, &text.id, {}, 0, {}, range},
          {static_cast<std::uint32_t>(index), static_cast<std::uint32_t>(groups.size())}, property).weighted(), 0.0, 1.0);
      if (weight == 0) continue;
      const auto target = text_effector_value(effector, property);
      for (const auto i : group.members) {
        auto& member = members[i];
        if (std::string_view(name) == "fill.color") member.color = blend_text_color(member.color, std::get<Color>(*target), weight);
        else {
          if (!member.stroke) { member.stroke.emplace(); member.stroke->color = member.color; member.stroke->width = 0; }
          if (std::string_view(name) == "stroke.width") member.stroke->width += (std::get<double>(*target) - member.stroke->width) * weight;
          else member.stroke->color = blend_text_color(member.stroke->color, std::get<Color>(*target), weight);
        }
      }
    }
  }
}

void text_reveal(const EffectorIntent& effector, const TextEffectorPreparation* prepared,
    std::vector<TextMember>& members, std::vector<TextCaretRequest>& carets) {
  if (!prepared) return;
  const auto found = std::ranges::find_if(prepared->reveals, [&](const auto& r) { return r.effector == effector.id; });
  if (found == prepared->reveals.end()) return;
  for (auto& member : members)
    if (std::ranges::any_of(found->hidden, [&](const auto& range) { return range.start < member.byte_end && range.end > member.byte_start; }))
      member.visible = false;
  if (found->caret) carets.push_back({&effector, *found->caret, found->complete});
}

std::shared_ptr<const EvaluatedTextLayout> transformed_text_layout(const EvaluatedTextLayout& layout,
                                                                 const std::vector<TextMember>& members) {
  auto result = std::make_shared<EvaluatedTextLayout>(layout);
  bool has_bounds{}; result->geometry_bounds = {};
  for (const auto& member : members) {
    for (auto i = member.glyph_start; i < member.glyph_end; ++i) {
      auto& glyph = result->glyphs[i];
      if (const auto* line = line_for(layout, glyph.byte_start); line && !glyph.caret_metrics)
        glyph.caret_metrics = Point{line->ascent, line->descent};
      glyph.position = transform_point(member.transform, glyph.position);
      const auto vector = [&](Point p) { return Point{member.transform.a * p.x + member.transform.c * p.y, member.transform.b * p.x + member.transform.d * p.y}; };
      glyph.tangent = vector(glyph.tangent); glyph.normal = vector(glyph.normal);
      glyph.on_path = true; // Shared caret geometry uses this transformed basis.
      glyph.outline = member.visible ? transform_canonical_path(glyph.outline, member.transform) : std::make_shared<CanonicalPath>();
      if (glyph.outline) include_bounds(glyph.outline->bounds, result->geometry_bounds, has_bounds);
    }
  }
  for (std::size_t line = 0; line < result->lines.size(); ++line) {
    Rect bounds{}; bool has_line{}; double baseline{}; std::size_t count{};
    for (const auto& member : members) if (member.line_index == line) {
      include_bounds(member.fallback_bounds, bounds, has_line); baseline += member.baseline_start.y; ++count;
    }
    if (!count) continue;
    auto& target = result->lines[line]; target.baseline = baseline / count;
    target.ascent = std::max(0.0, target.baseline - bounds.y); target.descent = std::max(0.0, bounds.y + bounds.height - target.baseline); target.width = bounds.width;
  }
  result->layout_bounds = united(result->layout_bounds, result->geometry_bounds);
  return result;
}

void append_text_caret(const TextIntent& text, const EvaluatedTextLayout& layout, const TextCaretRequest& request,
                       double seconds, std::vector<TextMember>& members) {
  const auto& effector = *request.effector;
  if (request.complete && text_effector_switch(effector, "caret.hide_complete")) return;
  if (text_effector_switch(effector, "caret.blink")) {
    const auto phase = seconds / text_effector_number(effector, "caret.period") + text_effector_number(effector, "caret.phase");
    if (phase - std::floor(phase) >= text_effector_number(effector, "caret.duty")) return;
  }
  auto found = std::ranges::find_if(members, [&](const auto& member) { return member.byte_start <= request.byte && member.byte_end > request.byte; });
  bool trailing{};
  if (found == members.end()) { found = std::ranges::find_if(members, [&](const auto& member) { return member.byte_end == request.byte; }); trailing = true; }
  if (found == members.end() || found->glyph_start >= layout.glyphs.size()) return;
  const auto& glyph = layout.glyphs[found->glyph_start];
  const auto* line = line_for(layout, found->byte_start);
  const double ascent = line ? line->ascent : text.size * .8, descent = line ? line->descent : text.size * .2;
  const double height = (ascent + descent) * text_effector_number(effector, "caret.size");
  const double thickness = std::max(.01, height * text_effector_number(effector, "caret.width"));
  double advance{}; for (auto i = found->glyph_start; i < found->glyph_end; ++i) advance += layout.glyphs[i].advance;
  const auto shape = text_effector_mode(effector, "caret.shape");
  const double width = shape == "bar" ? thickness : std::max(thickness, advance);
  const double y = (shape == "underline" ? descent - thickness : -ascent) + text_effector_number(effector, "caret.offset_y");
  const auto begin = std::ranges::lower_bound(layout.logical_carets, found->byte_start);
  const auto end = std::ranges::lower_bound(layout.logical_carets, found->byte_end);
  const auto at = std::ranges::lower_bound(layout.logical_carets, request.byte);
  const double fraction = trailing ? 1.0 : end > begin ? double(at - begin) / double(end - begin) : 0.0;
  const double x = advance * (glyph.rtl ? 1.0 - fraction : fraction) + text_effector_number(effector, "caret.offset_x");
  Rect bounds{x, y, width, shape == "underline" ? thickness : height};
  auto path = std::make_shared<CanonicalPath>(); path->bounds = bounds;
  path->elements = {{PathVerb::move, {{{x, y}, {}, {}}}}, {PathVerb::line, {{{x + bounds.width, y}, {}, {}}}},
      {PathVerb::line, {{{x + bounds.width, y + bounds.height}, {}, {}}}}, {PathVerb::line, {{{x, y + bounds.height}, {}, {}}}}, {PathVerb::close, {}}};
  AffineTransform basis{glyph.tangent.x, glyph.tangent.y, glyph.normal.x, glyph.normal.y, glyph.position.x, glyph.position.y};
  TextMember caret; caret.byte_start = caret.byte_end = request.byte; caret.color = found->color;
  if (text_effector_switch(effector, "caret.custom_color")) caret.color = std::get<Color>(*text_effector_value(effector, "effector.text.caret.color"));
  caret.glyph_start = caret.glyph_end = layout.glyphs.size(); caret.path = transform_canonical_path(path, compose(found->transform, basis));
  members.push_back(std::move(caret));
}
