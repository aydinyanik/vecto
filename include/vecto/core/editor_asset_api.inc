  ActionResult import_native_asset(const application::NativeAsset&, const std::string& name,
      CreationMode mode = CreationMode::normal);
  // Setup preset application (docs/plans/setup-presets.md section 4): one undo step, Insert as Hierarchy.
  ActionResult apply_setup_preset(const application::NativeAsset&, const std::string& name,
      const std::vector<application::SetupInputAssignment>&);
  ActionResult publish_native_asset(const Uuid& originating_document,
      std::shared_ptr<const AssetLibraryEdit>);
