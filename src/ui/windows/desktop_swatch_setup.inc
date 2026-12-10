    // Fill/Stroke targets shared by the Swatches and Color docks.
    const auto appearance_color_targets = [this](bool stroke) {
      std::vector<vecto::core::AppearanceEntrySelection> selections;
      const auto kind = stroke ? vecto::core::AppearanceEntryKind::stroke : vecto::core::AppearanceEntryKind::fill;
      for (const auto& id : editor_.session.selection().ordered) {
        const auto* appearance = Slice005Controls::editable_vector_appearance(editor_.session.document(), id);
        if (!appearance) continue;
        const auto& entries = appearance->base_entries;
        const auto enabled = [&](vecto::core::AppearanceEntryKind wanted) {
          return std::ranges::find_if(entries, [&](const vecto::core::AppearanceEntry& entry) {
            return entry.kind == wanted && entry.enabled;
          });
        };
        auto found = std::ranges::find(entries, kind, &vecto::core::AppearanceEntry::kind);
        // Fill targets an object without an enabled Fill use its enabled Stroke.
        if (!stroke && enabled(kind) == entries.end())
          if (const auto outline = enabled(vecto::core::AppearanceEntryKind::stroke); outline != entries.end())
            found = outline;
        if (found != entries.end())
          selections.push_back({{vecto::core::AppearanceOwnerKind::base, appearance->owner}, found->id});
      }
      return selections;
    };
    // Painting tools take a picked color as the brush color (Swatches and Color docks).
    const auto ink_active = [this] {
      return canvas_->paint_brush_tool_active() || canvas_->fill_tool_active() || canvas_->blob_brush_tool_active();
    };
    const auto set_ink = [this](vecto::core::Color color, const vecto::core::Uuid& swatch) {
      // The Blob Brush draws vector fills with its own color (no swatch link). Set it
      // first: the Paint Brush change below refreshes the panels.
      auto blob = canvas_->blob_brush_settings();
      blob.color = color;
      canvas_->set_blob_brush_settings(blob);
      auto brush = paint_field_brush();
      brush.color = color;
      brush.swatch = swatch;
      set_paint_field_brush(brush);
    };
    canvas_->color_key_targets = [this, appearance_color_targets] {
      return appearance_color_targets(swatch_stroke_target_);
    };
    swatches_panel_ = new SwatchesPanel(editor_, {
        .targets = appearance_color_targets,
        .stroke_active = [this] { return swatch_stroke_target_; },
        .preview = [this] { canvas_->submit_scene(); },
        .changed = [this] { canvas_->submit_scene(); sync_panels(); },
        .failed = [this](QString error) { show_warning(std::move(error)); },
        .document_label = [this] { return document_path_.isEmpty() ? QString{} : QFileInfo(document_path_).fileName(); },
        .ink_active = ink_active,
        .set_ink = set_ink,
        .color_sets_active = [this] { return canvas_->paint_brush_tool_active(); },
        .open_in_color_panel = [this](vecto::core::Color color, QString label) {
          workspace_docks_->activatePanel(QStringLiteral("color"));
          if (color_panel_) color_panel_->showReference(color, std::move(label));
        }},
        workspace_docks_->panelDock(QStringLiteral("swatches")));
    // Ctrl+Alt sampling resolves the solid Fill/Stroke under the pointer from the
    // evaluated canvas scene (no renderer readback) and links with it.
    swatch_sampling_hooks().color_link_at = [self = QPointer<QWidget>(this), this](QPoint global) {
      if (!self || !canvas_) return ColorLinkSample{};
      return canvas_->color_link_at_global(global);
    };
    // SWATCH-002: mini swatch button below the last tool of the left tool rail.
    tool_rail_->set_swatches(new RailSwatchPalette(editor_, *swatches_panel_, tool_rail_));
    color_panel_ = new ColorPanel(editor_, *swatches_panel_, {
        .targets = appearance_color_targets,
        .stroke_active = [this] { return swatch_stroke_target_; },
        .set_stroke_active = [this](bool stroke) { swatch_stroke_target_ = stroke; },
        .preview = [this] { canvas_->submit_scene(); },
        .changed = [this] { canvas_->submit_scene(); sync_panels(); },
        .failed = [this](QString error) { show_warning(std::move(error)); },
        .ink_active = ink_active,
        .ink_color = [this] {
          return canvas_->blob_brush_tool_active() ? canvas_->blob_brush_settings().color : paint_field_brush().color;
        },
        .set_ink = [set_ink](vecto::core::Color color) { set_ink(color, {}); }},
        workspace_docks_->panelDock(QStringLiteral("color")));
