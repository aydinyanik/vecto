  void layer_color(QVBoxLayout& layout, std::size_t index, bool high) {
    const std::string member = high ? "color_high" : "color_low";
    const auto addresses = [this, index, member] { return layer_addresses(index, member); };
    const auto edit = [this, addresses](core::Color color, bool rgb_only) {
      std::vector<core::AnimationSample> values;
      for (const auto& address : addresses()) {
        auto next = color;
        if (rgb_only) {
          const auto current = core::animation_base_value(editor_.session.displayed_document(), address.owner, address.property);
          if (!current || !std::holds_alternative<core::Color>(*current)) continue;
          next.alpha = std::get<core::Color>(*current).alpha;
        }
        values.push_back({{}, address.owner, address.property, next});
      }
      if (numeric_edit_.check(editor_.colors.edit_color_values(values, "Field Color"))) preview_();
    };
    const core::FieldAssignment defaults;
    auto* control = new CompactAppearanceColorControl(high ? "To" : "From", false, {
        [this] { return numeric_edit_.begin("Field Color"); },
        [edit](core::Color color) { edit(color, false); },
        [this] { finish_strength(true); }, [this] { finish_strength(false); }, {}}, nullptr,
        high ? defaults.color_high : defaults.color_low);
    control->setObjectName(QString::fromStdString("FieldLayer_" + member));
    control->setSamplePreview([edit](core::Color color) { edit(color, true); });
    control->configureAnimation(editor_, addresses, [this] { refresh(); committed_(); }, failed_);
    const auto update = [this, control, index, member] {
      const auto value = layer_display_value(index, member);
      control->setMixedColor(!value);
      if (value) control->setColor(std::get<core::Color>(*value));
    };
    layout.addWidget(control); update(); value_refreshers_.push_back(update);
  }
  void build_typed_layer_properties(QVBoxLayout& layout, const core::Uuid& owner, std::size_t index,
      core::FieldLayerKind kind) {
    const auto targets = shared_field_targets(owner);
    const auto supports = [&](std::string_view property) {
      return std::ranges::any_of(targets, [&](const auto& option) { return option.property == property; });
    };
    const bool vector_target = std::ranges::any_of(targets, [](const auto& option) { return bool(core::field_vector_target(option.property)); });
    // Text objects drive their fill and stroke colors and their Text Content (data-sources.md 9.5).
    const bool color_target = supports("effector.color") || supports(core::kTextFieldFillColor) ||
        supports(core::kTextFieldStrokeColor);
    const bool text_target = supports(core::kTextFieldContent);
    if (kind == core::FieldLayerKind::source) {
      auto* container = new QWidget; auto* form = new QVBoxLayout(container); form->setContentsMargins(0, 0, 0, 0);
      auto* type = new QComboBox; type->setObjectName("FieldLayer_value_type"); type->setAccessibleName("Value output type");
      type->addItems({"Scalar", "Vector2", "Color", "Text"}); bind_combo_default(type, 0); bind_layer_key(type, index, "value_type");
      auto* model = qobject_cast<QStandardItemModel*>(type->model());
      model->item(1)->setEnabled(vector_target); model->item(2)->setEnabled(color_target);
      model->item(3)->setEnabled(text_target);
      bind_attribute_help(type, "layer.value_type");
      connect(type, &QComboBox::activated, type, [this, index](int value) {
        if (value >= 0) finish(edit_layer(index, [=, this](auto& layer) { layer.value_type = core::FieldValueType(value); default_optical_flow_vector_range(layer); }));
      });
      form->addWidget(type);
      auto* vectors = new QWidget; auto* vector_form = new QVBoxLayout(vectors); vector_form->setContentsMargins(0, 0, 0, 0);
      // One row per range end keeps each vector's X/Y pair together.
      for (const bool high : {false, true}) {
        auto* row = new QHBoxLayout; row->setSpacing(6);
        for (const bool y : {false, true}) {
          auto* column = new QVBoxLayout;
          layer_number(*column, index, high ? (y ? "vector_high.y" : "vector_high.x") : (y ? "vector_low.y" : "vector_low.x"),
              high ? (y ? "To Y" : "To X") : (y ? "From Y" : "From X"), [high, y](auto& layer) -> double& {
                auto& point = high ? layer.vector_high : layer.vector_low; return y ? point.y : point.x;
              });
          row->addLayout(column, 1);
        }
        vector_form->addLayout(row);
      }
      form->addWidget(vectors);
      auto* colors = new QWidget; auto* color_form = new QVBoxLayout(colors); color_form->setContentsMargins(0, 0, 0, 0);
      layer_color(*color_form, index, false); layer_color(*color_form, index, true); form->addWidget(colors);
      const auto update = [this, index, container, type, vectors, colors] {
        const auto mode = layer_display_value(index, "mode"), value = layer_display_value(index, "value_type");
        const int selected = value ? int(std::get<std::int64_t>(*value)) : -1;
        const QSignalBlocker blocker(type); type->setCurrentIndex(selected);
        container->setVisible(!mode || std::get<std::int64_t>(*mode) == 1);
        vectors->setVisible(selected < 0 || selected == 1); colors->setVisible(selected < 0 || selected == 2);
      };
      layout.addWidget(container); update(); value_refreshers_.push_back(update);
    }
    auto* diagnostic = new QLabel; diagnostic->setWordWrap(true); diagnostic->setObjectName("FieldLayerTypeDiagnostic");
    const auto update = [this, index, kind, owner, diagnostic, targets, vector_target, color_target, text_target] {
      QString message;
      const auto* layers = core::field_layers(editor_.session.displayed_document(), owner);
      if (!layers || index >= layers->size()) return;
      const auto& layer = (*layers)[index];
      if (layer.mode == core::FieldLayerMode::value) {
        if (kind == core::FieldLayerKind::source) {
          if (layer.value_type == core::FieldValueType::vector2 && (!vector_target || !std::ranges::any_of(targets, [&](const auto& option) {
                auto vector = core::field_vector_target(option.property);
                return vector && (core::field_assignment_affects(layer, vector->x) || core::field_assignment_affects(layer, vector->y));
              }))) message = "Vector2 requires a vector target or one of its components.";
          if (layer.value_type == core::FieldValueType::text) {
            if (!text_target || !core::field_assignment_affects(layer, core::kTextFieldContent))
              message = "Text requires the Text Content target of a Text object.";
            else if (!core::text_valued_layer(editor_.session.displayed_document(), layer))
              message = "Only a Data Source Field with Output Text supplies text; this Field's numbers combine as numbers.";
          }
          if (layer.value_type == core::FieldValueType::color) {
            const bool affects = core::field_assignment_affects(layer, "effector.color") ||
                core::field_assignment_affects(layer, core::kTextFieldFillColor) ||
                core::field_assignment_affects(layer, core::kTextFieldStrokeColor);
            if (!color_target || !affects) message = "Color requires a Color target.";
            else if (layer.blend_mode != core::FieldBlendMode::replace && layer.blend_mode != core::FieldBlendMode::average)
              message = "Color supports Replace or Average. This layer is inactive.";
          }
        } else if (kind != core::FieldLayerKind::group && std::ranges::any_of(*layers, [](const auto& value) {
            return value.mode == core::FieldLayerMode::value && value.value_type == core::FieldValueType::color;
          })) {
          message = "Color values bypass this processor; scalar Masks remain supported.";
        } else if (std::ranges::any_of(*layers, [this](const auto& value) {
                     return core::text_valued_layer(editor_.session.displayed_document(), value);
                   })) {
          message = "Text values bypass this processor; it changes numbers only.";
        }
        if (kind == core::FieldLayerKind::invert && std::ranges::any_of(*layers, [](const auto& value) {
            return value.mode == core::FieldLayerMode::value && value.value_type == core::FieldValueType::vector2;
          })) message = "Invert supports scalar Values and Masks only.";
      }
      diagnostic->setText(message); diagnostic->setVisible(!message.isEmpty());
    };
    layout.addWidget(diagnostic); update(); value_refreshers_.push_back(update);
  }
