  std::vector<core::Uuid> field_owners() const;
  bool matching_layer(const std::vector<core::FieldAssignment>& layers, std::size_t index) const;
  template<class Edit> core::ActionResult edit_layer(std::size_t index, Edit edit) {
    std::vector<std::pair<core::Uuid, std::vector<core::FieldAssignment>>> lists;
    for (const auto& owner : field_owners()) {
      const auto* shown = core::field_layers(editor_.session.displayed_document(), owner);
      if (!shown || !matching_layer(*shown, index)) continue;
      auto next = *shown;
      if constexpr (requires { edit(owner, next[index]); }) edit(owner, next[index]);
      else edit(next[index]);
      lists.emplace_back(owner, std::move(next));
    }
    return editor_.fields.set_field_layer_lists(std::move(lists));
  }
  std::vector<core::AnimationPropertyAddress> layer_addresses(std::size_t index, std::string_view member) const;
  AnimationKeyButton* bind_layer_key(QWidget* widget, std::size_t index, std::string member);
  std::optional<core::AnimationValue> layer_display_value(std::size_t index, std::string_view member) const;
  void rebuild_fields();
  static void set_layer_mode(core::FieldAssignment& layer, core::FieldLayerMode mode);
  void default_optical_flow_vector_range(core::FieldAssignment& layer) const;
  std::vector<ModifierTargetOption> shared_field_targets(const core::Uuid& owner) const;
  MenuButton* layer_targets_button(const core::Uuid& owner, std::vector<std::string> selected,
      std::function<void(std::vector<std::string>)> changed, bool creation = false);
  void add_field_layer(core::FieldLayerKind kind, core::Uuid source = {});
  static QString layer_kind_label(core::FieldLayerKind kind);
