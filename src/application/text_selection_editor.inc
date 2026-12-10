ActionResult TextCommands::edit_text_effector_selections(const std::vector<Uuid>& targets,
    std::optional<SelectionSetRef> selection, std::optional<SelectionSetRef> replaced) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || targets.empty()) return failure("Finish the current edit first");
  if (selection && (!valid_selection_set_ref(*selection) || !selection->key.starts_with("characters/")))
    return failure("Choose a Character Selection Set");
  Document candidate = editor_.session_.document;
  for (const auto& id : targets) {
    const auto* source = candidate.find_effector(id);
    if (!source || source->kind != EffectorKind::text || editor_.session_.document.effective_lock(id, LockScope::full_branch))
      return failure("Select unlocked Text Effectors");
    auto edited = *source;
    if (replaced) std::erase(edited.text_selections, *replaced);
    if (!selection && !replaced) edited.text_selections.clear();
    if (selection && std::ranges::find(edited.text_selections, *selection) == edited.text_selections.end())
      edited.text_selections.push_back(*selection);
    if (!candidate.replace_effector(id, std::move(edited))) return failure("Invalid Character Selection references");
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate); editor_.evaluate(); editor_.push_history("Edit Text Effector Selections", before);
  return success();
}

ActionResult TextCommands::edit_character_selection(const Uuid& owner, std::string_view id,
                                                   std::string name, std::string_view action) {
  const auto* source = editor_.session_.document.find_text(owner);
  if (!editor_.session_.document_open || editor_.session_.transaction || !source || editor_.session_.document.effective_lock(owner, LockScope::full_branch))
    return failure("Select unlocked Text");
  if (editor_.session_.text_edit && (editor_.session_.text_edit->owner != owner || !editor_.session_.text_edit->composition.empty())) return failure("Finish the active text composition");
  auto edited = *source;
  auto set = std::ranges::find(edited.character_selections, id, &CharacterSelectionSet::id);
  const bool editing_range = action == "create" || action == "add" || action == "subtract";
  if (editing_range && (!editor_.session_.text_edit || editor_.session_.text_edit->selection_start() == editor_.session_.text_edit->selection_end()))
    return failure("Select characters in the text editor first");
  if (action == "create") {
    edited.character_selections.push_back({make_uuid_v7().text(), name.empty() ? "Character Selection" : name, {}});
    set = std::prev(edited.character_selections.end());
  }
  if (set == edited.character_selections.end()) return failure("Character Selection Set is missing");
  if (action == "create" || action == "add") set->ranges.push_back({editor_.session_.text_edit->selection_start(), editor_.session_.text_edit->selection_end()});
  else if (action == "subtract") {
    std::vector<TextSourceRange> result;
    const auto start = editor_.session_.text_edit->selection_start(), end = editor_.session_.text_edit->selection_end();
    for (const auto& r : set->ranges) {
      if (r.end <= start || r.start >= end) result.push_back(r);
      else {
        if (r.start < start) result.push_back({r.start, start});
        if (r.end > end) result.push_back({end, r.end});
      }
    }
    set->ranges = std::move(result);
  } else if (action == "rename") set->name = std::move(name);
  else if (action == "delete") edited.character_selections.erase(set);
  else if (action == "words" || action == "lines") {
    const EvaluatedTextLayout* layout{};
    for (const auto& item : editor_.evaluation_.evaluator().scene().items) if (item.source == owner && item.text_layout) { layout = item.text_layout.get(); break; }
    if (!layout) return failure("Text layout is unavailable");
    for (auto& range : set->ranges) {
      auto expanded = range;
      if (action == "lines") {
        for (const auto& line : layout->lines) if (line.byte_start < range.end && line.byte_end > range.start) {
          expanded.start = std::min(expanded.start, line.byte_start); expanded.end = std::max(expanded.end, line.byte_end);
        }
      } else {
        std::vector<std::uint32_t> words;
        for (const auto& glyph : layout->glyphs) if (glyph.byte_start < range.end && glyph.byte_end > range.start)
          words.push_back(glyph.word_index);
        for (const auto& glyph : layout->glyphs) if (glyph.word_index != UINT32_MAX && std::ranges::find(words, glyph.word_index) != words.end()) {
          expanded.start = std::min(expanded.start, glyph.byte_start); expanded.end = std::max(expanded.end, glyph.byte_end);
        }
      }
      range = expanded;
    }
  } else return failure("Unknown Character Selection command");
  for (auto& selection : edited.character_selections) {
    std::ranges::sort(selection.ranges, {}, &TextSourceRange::start);
    std::vector<TextSourceRange> merged;
    for (const auto& r : selection.ranges) {
      if (!merged.empty() && r.start <= merged.back().end) merged.back().end = std::max(merged.back().end, r.end);
      else merged.push_back(r);
    }
    selection.ranges = std::move(merged);
  }
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_text(owner, std::move(edited))) return failure("Invalid Character Selection Set");
  editor_.evaluate();
  if (!editor_.session_.text_edit) editor_.push_history("Edit Character Selection Set", before);
  return success();
}
