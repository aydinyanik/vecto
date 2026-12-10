    const auto stroke_material_targets=[this](std::string_view field) {
      auto targets=selected_entries();
      if(targets.empty()) if(const auto current=selected_entry()) targets.push_back(*current);
      std::erase_if(targets,[&](const auto& target) {
        return !core::animatable_property_type(editor_.session.document(),target.target.id,
            core::path_material_animation_property(target.entry,field));
      });
      return targets;
    };
    stroke_settings_ = new StrokeSettingsControls(
        StrokeSettingsControls::Callbacks{
            [this](const core::AppearanceProperties& properties) { edit_selected(properties); },
            [this](const core::AppearanceProperties& properties) { stream_selected(properties); },
            [this] { finish_parameter_gesture(); },
            [this] { cancel_parameter_gesture(); },
            [this] {
              if (const auto selected = selected_entry())
                complete(editor_.appearance.expand_appearance_stroke(*selected));
            },
            [this](bool enabled) {
              auto targets = selected_entries();
              if (targets.empty()) if (const auto current = selected_entry())
                targets.push_back(*current);
              complete(editor_.appearance.set_path_length_material(targets,enabled,core::PathGradientMode::linear));
            },
            [this,stroke_material_targets](core::PathGradientMode mode) {
              const auto result=editor_.appearance.set_path_gradient_mode(stroke_material_targets("mode"), mode);
              if (result.ok && mode!=core::PathGradientMode::along_curve && mode!=core::PathGradientMode::index)
                editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::parameter_widgets);
              complete(result);
            },
            appearance_color,
            PathLengthGradientControls::Callbacks{
              [this](double position, core::Color color) {
                if (const auto current = selected_entry())
                  complete(editor_.appearance.add_path_gradient_stop(*current, position, color));
              },
              [this](core::Uuid stop) {
                if (const auto current = selected_entry())
                  complete(editor_.appearance.delete_path_gradient_stops({{*current, stop}}));
              },
              [this](core::Uuid stop, double position) {
                 preview_gradient_edit(editor_.appearance.move_path_gradient_stops(corresponding_stops(stop,true), position));
              },
              [this](core::Uuid stop, core::Color color) {
                 preview_gradient_edit(editor_.appearance.set_path_gradient_stop_colors(corresponding_stops(stop,true), color));
              },
              [this](core::Uuid stop, double opacity) {
                const auto result = editor_.colors.edit_color_component(stop_key_addresses(stop,"color",true),
                    core::ColorAnimationComponent::alpha,opacity);
                preview_gradient_edit(result);
              },
              [this](core::GradientStopArrangement arrangement) {
                if (const auto current = selected_entry())
                  complete(editor_.appearance.arrange_path_gradient_stops(*current, arrangement));
              },
              [this,stroke_material_targets](core::GradientExtendMode extend) {
                complete(editor_.appearance.set_path_gradient_extend(stroke_material_targets("extend"), extend));
              },
              [this](std::vector<core::GradientSample> samples) {
                if (const auto current = selected_entry())
                  complete(editor_.appearance.set_sampled_path_gradient(*current, samples,
                      std::min<std::size_t>(256U, samples.size())));
              },
              [this](std::size_t count) {
                if (const auto current = selected_entry()) {
                  const auto result = editor_.appearance.set_gradient_sample_cleanup(*current, count, true);
                  preview_gradient_edit(result);
                  return result.ok;
                }
                return false;
              },
              [this] {
                if (editor_.session.transaction_active()) return true;
                const auto result = editor_.session.begin_transaction("Edit Stroke Gradient Key");
                if (!result.ok) fail(QString::fromStdString(result.message));
                return result.ok;
              },
              [this] {
                if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
                changed_(); refresh();
              },
              [this] {
                if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
                previewed_(); refresh();
              },
              [this](const std::vector<core::GradientStop>& value) {
                auto entries = selected_entries();
                if (entries.empty()) if (const auto current = selected_entry()) entries.push_back(*current);
                const auto result = editor_.appearance.set_gradient_value(entries, value, true);
                if (!result.ok) fail(QString::fromStdString(result.message));
                else { previewed_(); refresh(); }
                return result.ok;
              },
              [this,stroke_material_targets](bool value) {
                complete(editor_.appearance.reverse_path_gradients(stroke_material_targets("reverse"),value));
              },
              [this,stroke_material_targets](const core::MaterialProperties& properties) {
                preview_gradient_edit(editor_.appearance.set_path_gradient_properties(
                    stroke_material_targets("mode"),properties));
              },
              [this](core::Uuid stop, core::GradientStopInterpolation interpolation) {
                preview_gradient_edit(editor_.appearance.edit_gradient_stop_shape(corresponding_stops(stop, true),
                    "interpolation", std::string(core::gradient_stop_interpolation_name(interpolation)), true));
              },
              [this](core::Uuid stop, double midpoint) {
                preview_gradient_edit(editor_.appearance.edit_gradient_stop_shape(corresponding_stops(stop, true),
                    "midpoint", midpoint, true));
              }}}, parameters_);
    stroke_settings_->solidColorControl()->configureAnimation(editor_,[this]{return appearance_color_session_->animationAddresses();},
        [this]{changed_(); refresh();},failed_);
    stroke_settings_->configureMaterialAnimation(editor_,[this](std::string_view field){return material_addresses(field,true);},
        [this]{changed_(); refresh();},failed_);
    stroke_settings_->configureNoiseAnimation(editor_,[this](std::string_view field) {
      auto entries=selected_entries();
      if(entries.empty()) if(const auto selected=selected_entry()) entries.push_back(*selected);
      std::vector<core::AnimationPropertyAddress> result;
      for(const auto& entry:entries) {
        const auto property=core::material_noise_animation_property(entry.entry,field);
        if(core::animatable_property_type(editor_.session.document(),entry.target.id,core::path_material_animation_property(entry.entry,"mode")) &&
            core::animatable_property_type(editor_.session.document(),entry.target.id,property)) result.push_back({entry.target.id,property});
      }
      return result;
    },[this]{changed_(); refresh();},failed_,previewed_);
    stroke_settings_->configureWidthAnimation(editor_,[this] {
      auto entries=selected_entries();
      if(entries.empty()) if(const auto selected=selected_entry()) entries.push_back(*selected);
      return entries;
    },[this]{changed_(); refresh();},failed_);
    stroke_settings_->configureStrokeAnimation(editor_,[this](std::string_view field) {
      auto selections=selected_entries();
      if(selections.empty()) if(const auto selected=selected_entry()) selections.push_back(*selected);
      std::vector<core::AnimationPropertyAddress> addresses;
      for(const auto& selection:selections) {
        const auto property=core::stroke_animation_property(selection.entry,field);
        if(core::animatable_property_type(editor_.session.document(),selection.target.id,property))
          addresses.push_back({selection.target.id,property});
      }
      return addresses;
    },[this]{changed_(); refresh();},failed_);
    stroke_settings_->configureAnimation(editor_,[this](const core::Uuid& stop,std::string_view field) {
      return stop_key_addresses(stop,field,true);
    },[this]{changed_(); refresh();},failed_);
    // SWATCH-002 gradient swatch link on the Stroke gradient editor.
    stroke_settings_->configureSwatchLink(editor_,[this]{return gradient_field_addresses(true);},
        [this](const core::Uuid& stop,std::string_view field){return stop_key_addresses(stop,field,true);},
        [this]{changed_(); refresh();},failed_);
    stroke_settings_->setVisible(false);
    layout->addWidget(stroke_settings_);
