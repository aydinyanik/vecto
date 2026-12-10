rows_->effectsDropRequested = [this](QListWidgetItem* target, bool after, bool inside, bool copy) {
  const auto selections = selected_effects();
  if (selections.empty()) return false;
  std::optional<core::Uuid> anchor;
  // Below the stack, or on an entry the object owns, keeps the effects' own Style.
  core::Uuid stack = selections.front().definition;
  if (target) {
    const auto role = target->data(Qt::UserRole).toString();
    const core::Uuid id{target->data(Qt::UserRole + 1).toString().toStdString()};
    if (role == QStringLiteral("tag")) {
      stack = id;
    } else if (role == QStringLiteral("effect")) {
      stack = id;
      anchor = core::Uuid{target->data(Qt::UserRole + 3).toString().toStdString()};
    } else if (role == QStringLiteral("entry")) {
      const auto kind = static_cast<core::AppearanceOwnerKind>(target->data(Qt::UserRole + 2).toInt());
      if (kind == core::AppearanceOwnerKind::style_definition) stack = id;
    } else {
      return false;
    }
  }
  QTimer::singleShot(0, this, [this, selections, stack, anchor, after, inside, copy] {
    complete(copy ? editor_.effects.copy_effects(selections, stack, anchor, after, inside)
                  : editor_.effects.move_effects(selections, anchor, after, inside, stack));
  });
  return true;
};
