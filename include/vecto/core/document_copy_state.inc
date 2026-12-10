  using CopyIds = std::unordered_map<std::string, Uuid>;
  [[nodiscard]] std::vector<Uuid> copy_hierarchy_into(Document& destination,
      const std::vector<Uuid>& ids, const HierarchyTarget& target,
      std::string* transfer_error = nullptr, bool link_audio_chains = false,
      const CopyIds* bindings = nullptr, CopyIds* copied = nullptr, std::vector<Uuid>* missing = nullptr,
      bool retain_bound_sources = false) const;
  bool finish_hierarchy_transfer(const Document& source, const CopyIds& ids,
      double source_fps, double target_fps, std::string& error, const CopyIds* bindings = nullptr);
  [[nodiscard]] bool clone_appearance(const Uuid& source, const Uuid& target, bool link_definitions,
      const Document* origin = nullptr, CopyIds* transfer_ids = nullptr, bool link_audio_chains = false);
  StyleDefinitionIntent clone_style_definition(const StyleDefinitionIntent&,
      const Document* origin = nullptr, CopyIds* transfer_ids = nullptr);
  void clone_appearance_animation(const Uuid& owner, const Uuid& target,
      const CopyIds& ids, bool doubled_offsets = false, bool mapped_only = false,
      const Document* origin = nullptr);
