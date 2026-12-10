  // Inspection is transient navigation. Style definitions and FX retain their
  // existing identities, property bindings and shared-owner edit semantics.
  QWidget* effect_fields_page() const;
  // FX Graph nodes' Mask input settings (docs/features/fx-graph.md, section 14).
  QWidget* effect_mask_page() const;
  QWidget* effect_compositing_page() const;
  void set_inspect_requested(std::function<void(core::Uuid)> callback,
                             bool host_effect_inspector = true);
  // Only a host that inspects effects needs their controls built ahead of use.
  void prebuild_effect_controls();
  void set_style_scope(std::optional<core::Uuid> style);
  void set_entry_selection_changed(EntrySelectionChanged callback);

 private:
  QVBoxLayout* setup_inspection_groups(QVBoxLayout* layout);

  void inspect_row(QListWidgetItem* row);

  void update_inspection_layout();

 public:
