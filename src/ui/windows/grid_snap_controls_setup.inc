    static constexpr std::array<const char*, 4> grid_snap_labels{
        "Grid Spacing X", "Grid Spacing Y", "Offset X", "Offset Y"};
    core::BendIntent grid_defaults; grid_defaults.kind = core::DeformerKind::grid_snap;
    for (std::size_t i = 0; i < core::kGridSnapProperties.size(); ++i) {
      core::visit_grid_snap_parameter(grid_defaults, core::kGridSnapProperties[i],
          [&](double initial, double, double) {
            advanced(QString::fromLatin1(grid_snap_labels[i]), core::kGridSnapProperties[i], initial);
            return true;
          });
      auto* numeric = advanced_fields_.back().second;
      auto* field = numeric->editor();
      field->setKeyboardTracking(false);
      const auto help = i < 2
          ? QStringLiteral("Grid spacing in modifier-local document units. The modifier's transform positions and rotates the grid.")
          : QStringLiteral("Grid origin offset in modifier-local document units.");
      numeric->setToolTip(help); field->setAccessibleDescription(help);
    }
    grid_snap_fuse_ = new MixedStateCheckBox(QStringLiteral("Fuse"), this);
    grid_snap_fuse_->setObjectName(QString::fromUtf8(core::kGridSnapFuse.data(), core::kGridSnapFuse.size()));
    grid_snap_fuse_->setAccessibleName(QStringLiteral("Fuse"));
    grid_snap_fuse_->setToolTip(QStringLiteral("Keep the first point at each occupied grid position within each point cloud. Collapse neighboring curve nodes that snap together; separate contours stay separate."));
    grid_snap_fuse_->setAccessibleDescription(grid_snap_fuse_->toolTip());
    radial_keys_.push_back(authored_property_key(editor_, std::string(core::kGridSnapFuse),
        changed_, failed_, grid_snap_fuse_, this));
    radial_keys_.back()->setBeforeCommand([this] { finish(); });
