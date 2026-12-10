// Included inside AssignmentControls. Resolve rows by referenced node identity,
// never by an index captured before a context menu or gesture was dispatched.
  std::vector<core::AnimationPropertyAddress> effector_strength_addresses(const core::Uuid& effector) const;

  template <typename Edit>
  core::ActionResult edit_effector_assignment(const core::Uuid& owner,
      const core::Uuid& effector, Edit edit) {
    const auto* source = effector_assignments(owner);
    if (!source) return {false, "Assignment owner is unavailable"};
    auto values = *source;
    for (auto& assignment : values)
      if (const auto* shown = core::sampler_strength_assignment(editor_.session.displayed_document(), owner,
          core::sampler_strength_property(assignment.effector_id))) assignment.strength = shown->strength;
    const auto found = std::ranges::find(values, effector, &core::EffectorAssignment::effector_id);
    if (found == values.end()) return {false, "Effector assignment is unavailable"};
    const auto previous = *found;
    edit(*found);
    // Returning a sampled strength to its authored base still needs a key.
    if (*found == previous) return {true, {}};
    return editor_.fields.set_effector_assignments(owner, std::move(values));
  }

  template <typename Edit>
  core::ActionResult edit_field_assignment(const core::Uuid& owner,
      const core::Uuid& field, Edit edit) {
    const auto* source = assignments(owner);
    if (!source) return {false, "Assignment owner is unavailable"};
    auto values = *source;
    const auto found = std::ranges::find(values, field, &core::FieldAssignment::field_id);
    if (found == values.end()) return {false, "Field assignment is unavailable"};
    edit(*found);
    if (values == *source) return {true, {}};
    return editor_.fields.set_field_assignments(owner, std::move(values));
  }

  template <typename T>
  void bind_effector_default(QWidget* field, core::Uuid owner, core::Uuid effector,
                             T core::EffectorAssignment::* member) {
    bind_property_reset(field, [this, owner, effector, member,
                               value = core::EffectorAssignment{}.*member] {
      if (editor_.session.transaction_active()) {
        failed_(QStringLiteral("Finish the active edit before resetting this field")); return;
      }
      finish(edit_effector_assignment(owner, effector, [member, value](auto& assignment) {
        assignment.*member = value;
      }));
    });
  }

  template <typename T>
  void bind_field_default(QWidget* field, core::Uuid owner, core::Uuid target,
                         T core::FieldAssignment::* member) {
    bind_property_reset(field, [this, owner, target, member,
                               value = core::FieldAssignment{}.*member] {
      if (editor_.session.transaction_active()) {
        failed_(QStringLiteral("Finish the active edit before resetting this field")); return;
      }
      finish(edit_field_assignment(owner, target, [member, value](auto& assignment) {
        assignment.*member = value;
      }));
    });
  }

  void finish_strength(bool commit);
  void finish_numeric_edit(const core::ActionResult& result);

  void bind_strength(ui::ScrubbableDoubleSpinBox* field, core::Uuid owner,
                     core::Uuid target, bool effector);
