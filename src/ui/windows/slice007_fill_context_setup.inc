    // Auto Range from the first evaluated item painted by the edited fill that
    // carries Data Gradient channels (a fluid surface, its grains or shards).
    const auto data_gradient_range=[this](core::DataGradientChannel channel) -> std::optional<std::pair<double, double>> {
      const auto selected = selected_entry();
      if (!selected) return std::nullopt;
      for (const auto& item : editor_.frame.scene().items) {
        if (!item.data_field || !item.data_field->grid ||
            std::ranges::none_of(item.appearance_program, [&](const auto& entry) { return entry.entry == selected->entry; }))
          continue;
        if (auto range = core::data_gradient_auto_range(*item.data_field->grid, channel)) return range;
      }
      return std::nullopt;
    };
    const auto edit_material=[this](const core::MaterialProperties& properties) {
      auto entries=gesture_entries_.empty() ? selected_entries() : gesture_entries_;
      if(entries.empty()) if(const auto selected=selected_entry()) entries.push_back(*selected);
      if(properties.noise || properties.noise_settings) entries=noise_entries(std::move(entries),false);
      if(core::material_animation_patch_present(properties)) std::erase_if(entries,[&](const auto& entry) {
        const auto address=core::material_animation_property(entry.entry,{});
        auto field=std::string_view(address);
        const auto* material=core::material_animation_target(editor_.session.document(),entry.target.id,field);
        return !material || !core::material_animation_patch_supported(*material,properties);
      });
      if(!entries.empty()) preview_gradient_edit(editor_.appearance.set_material_properties(entries,properties));
    };
    fill_settings_ = new FillSettingsControls(
        FillSettingsControls::Callbacks{
            [this, data_gradient_range](core::FillMaterialType type) {
              auto entries = selected_entries();
              if (entries.empty()) if (const auto selected = selected_entry()) entries.push_back(*selected);
              if (!entries.empty()) {
                const auto result = editor_.appearance.set_fill_material_type(entries, type);
                // A fresh Data Gradient fits its channel once the new type has evaluated.
                if (result.ok && type == core::FillMaterialType::data_gradient) {
                  complete(result);
                  const auto address = core::material_animation_property(entries.front().entry, {});
                  auto field = std::string_view(address);
                  const auto* material = core::material_animation_target(
                      editor_.session.document(), entries.front().target.id, field);
                  if (const auto range = material ? data_gradient_range(material->data_channel) : std::nullopt)
                    complete(editor_.appearance.set_material_properties(entries,
                        {.data_low = range->first, .data_high = range->second}));
                  return;
                }
                if (result.ok && (type == core::FillMaterialType::linear_gradient ||
                    type == core::FillMaterialType::radial_gradient ||
                    type == core::FillMaterialType::conic_gradient ||
                    type == core::FillMaterialType::diamond_gradient ||
                    type == core::FillMaterialType::freeform_gradient ||
                    type == core::FillMaterialType::noise ||
                    type == core::FillMaterialType::perlin_fbm ||
                    type == core::FillMaterialType::worley))
                  editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::parameter_widgets);
                complete(result);
              }
            },
            [edit_material](core::MappingSpace space) {edit_material({.mapping_space=space});},
            edit_material,
            [this](std::optional<core::Uuid> source) {
              auto entries = selected_entries();
              if (entries.empty()) if (const auto selected = selected_entry()) entries.push_back(*selected);
              if (!entries.empty()) complete(editor_.appearance.set_sdf_source(entries, std::move(source)));
            },
            [this](std::optional<core::Uuid> source) {
              auto entries = selected_entries();
              if (entries.empty()) if (const auto selected = selected_entry()) entries.push_back(*selected);
              if (!entries.empty()) complete(editor_.appearance.set_curvature_source(entries, std::move(source)));
            },
            [this](std::optional<core::Uuid> entry, std::optional<core::Uuid> replacement) {
              auto entries = selected_entries();
              if (entries.empty()) if (const auto selected = selected_entry()) entries.push_back(*selected);
              if (!entries.empty()) complete(editor_.appearance.edit_curvature_occluders(entries, entry, replacement));
            },
            [this](std::optional<core::Uuid> source) {
              auto entries = selected_entries();
              if (entries.empty()) if (const auto selected = selected_entry()) entries.push_back(*selected);
              if (!entries.empty()) complete(editor_.appearance.set_thickness_source(entries, std::move(source)));
            },
            [this](const core::Uuid& source) {
              return QString::fromStdString(std::string(editor_.session.document().name_of(source)));
            },
            [this](QPoint global) {
              return object_reference_lookup_
                  ? object_reference_lookup_(global)
                  : std::optional<core::Uuid>{};
            },
            [this](double offset, core::Color color) {
              if (const auto selected = selected_entry())
                complete(editor_.appearance.add_gradient_stop(*selected, offset, color));
            },
            [this](const core::Uuid& stop) {
              if (const auto selected = selected_entry())
                complete(editor_.appearance.delete_gradient_stop(*selected, stop));
            },
            [this](const core::Uuid& stop, double offset) {
               if (selected_entry()) {
                 const auto result = editor_.appearance.edit_gradient_components(corresponding_stops(stop,false), offset, false, false);
                 preview_gradient_edit(result);
              }
            },
            [this](const core::Uuid& stop, core::Color color) {
               if (selected_entry()) {
                 const auto result = editor_.appearance.edit_gradient_components(corresponding_stops(stop,false), color, true, false);
                 preview_gradient_edit(result);
              }
            },
            [this](const core::Uuid& stop, double opacity) {
              const auto result = editor_.colors.edit_color_component(stop_key_addresses(stop,"color",false),
                  core::ColorAnimationComponent::alpha,opacity);
              preview_gradient_edit(result);
            },
            [this](core::GradientStopArrangement arrangement) {
              if (const auto selected = selected_entry())
                complete(editor_.appearance.arrange_gradient_stops(*selected, arrangement));
            },
            [this](std::vector<core::GradientSample> samples) {
              if (const auto selected = selected_entry())
                complete(editor_.appearance.set_sampled_gradient(*selected, samples,
                    std::min<std::size_t>(256U, samples.size())));
            },
            [this](std::size_t count) {
              if (const auto selected = selected_entry()) {
                const auto result = editor_.appearance.set_gradient_sample_cleanup(*selected, count);
                preview_gradient_edit(result);
                return result.ok;
              }
              return false;
            },
            [this] {
              editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::parameter_widgets);
              previewed_();
            },
            [this] {
              if (parameter_edit_) return true;
              if (editor_.session.transaction_active()) return false;
              auto entries = selected_entries();
              if (entries.empty())
                if (const auto selected = selected_entry()) entries.push_back(*selected);
              if (entries.empty() || !parameter_edit_.begin("Edit Gradient Parameter")) return false;
              gesture_entries_ = std::move(entries);
              return true;
            },
            [this] { finish_parameter_gesture(); },
            [this] { cancel_parameter_gesture(); },
            appearance_color,
            [this](const std::vector<core::GradientStop>& value) {
              auto entries = gesture_entries_.empty() ? selected_entries() : gesture_entries_;
              if (entries.empty()) if (const auto current = selected_entry()) entries.push_back(*current);
              if (!parameter_edit_.check(editor_.appearance.set_gradient_value(entries, value))) return false;
              previewed_(); refresh();
              return true;
            },
            [this](std::optional<core::Uuid> source) {
              auto entries = selected_entries();
              if (entries.empty()) if (const auto selected = selected_entry()) entries.push_back(*selected);
              if (!entries.empty()) complete(editor_.appearance.set_pattern_source(entries, std::move(source)));
            },
            data_gradient_range,
            [this]() -> QString {
              const auto selected = selected_entry();
              if (!selected) return {};
              if (const auto* fluid = editor_.session.document().physics.fluid(selected->target.id); fluid && !fluid->record_data)
                return QStringLiteral("Turn on Data Gradient Data on this fluid tag to color by speed, foam and more");
              for (const auto& item : editor_.frame.scene().items)
                if (item.data_field && std::ranges::any_of(item.appearance_program,
                        [&](const auto& entry) { return entry.entry == selected->entry; })) return {};
              return QStringLiteral("No fluid data reaches this fill: use it on a FLIP Fluid or Granular object "
                                    "with Data Gradient Data on, or on one of its source shapes");
            },
            [this](const core::Uuid& stop, core::GradientStopInterpolation interpolation) {
              if (!selected_entry()) return;
              const auto result = editor_.appearance.edit_gradient_stop_shape(corresponding_stops(stop, false),
                  "interpolation", std::string(core::gradient_stop_interpolation_name(interpolation)), false);
              preview_gradient_edit(result);
            },
            [this](const core::Uuid& stop, double midpoint) {
              if (!selected_entry()) return;
              const auto result = editor_.appearance.edit_gradient_stop_shape(corresponding_stops(stop, false),
                  "midpoint", midpoint, false);
              preview_gradient_edit(result);
            }}, parameters_);
    fill_settings_->solidColorControl()->configureAnimation(editor_,[this]{return appearance_color_session_->animationAddresses();},
        [this]{changed_(); refresh();},failed_);
    fill_settings_->configureAnimation(editor_,[this](const core::Uuid& stop,std::string_view field) {
      return stop_key_addresses(stop,field,false);
    },[this]{changed_(); refresh();},failed_);
    fill_settings_->configureFreeform(editor_, [this] { return selected_entry(); },
        [this] { changed_(); refresh(); }, [this] { previewed_(); }, failed_);
    fill_settings_->configureNoiseAnimation(editor_,[this](std::string_view field) {
      auto entries=selected_entries();
      if(entries.empty()) if(const auto selected=selected_entry()) entries.push_back(*selected);
      std::vector<core::AnimationPropertyAddress> result;
      for(const auto& entry:noise_entries(std::move(entries),true)) result.push_back({entry.target.id,
        core::material_noise_animation_property(entry.entry,field)});
      return result;
    },[this]{changed_(); refresh();},failed_,previewed_);
    fill_settings_->configureMaterialAnimation(editor_,[this](std::string_view field){return material_addresses(field,false);},
        [this]{changed_(); refresh();},failed_);
    // SWATCH-002 gradient swatch link on the Fill gradient editor.
    fill_settings_->configureSwatchLink(editor_,[this]{return gradient_field_addresses(false);},
        [this](const core::Uuid& stop,std::string_view field){return stop_key_addresses(stop,field,false);},
        [this]{changed_(); refresh();},failed_);
    fill_settings_->setVisible(false);
    layout->addWidget(fill_settings_);
