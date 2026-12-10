  // Copies authored, closed hierarchies. Asset placement retains local coordinates;
  // preserve_artboard_coordinates converts static ancestor space for clipboard paste.
  // Rejection leaves this document intact. Bindings map source nodes to existing
  // nodes of this document: bound subtrees are not copied and references to them
  // are retargeted. Copied receives the source-to-copy id map.
  [[nodiscard]] std::vector<Uuid> import_hierarchy(const Document& source,
      const std::vector<Uuid>& ids, const HierarchyTarget& target, std::string& error,
      const std::unordered_map<std::string, Uuid>* bindings = nullptr,
      std::unordered_map<std::string, Uuid>* copied = nullptr, bool retain_bound_sources = false);
  // Nodes outside ids that the copied hierarchy references, including animated
  // reference keys, without repeats.
  [[nodiscard]] std::vector<Uuid> external_references(const std::vector<Uuid>& ids) const;
  // Rebind only references authored by one placed preset; supplied artwork is not rewritten.
  [[nodiscard]] bool retarget_preset_references(const PresetPlacement&,
      const std::unordered_map<std::string, Uuid>& replacements);
