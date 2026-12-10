    // Context actions share the header controls' eligibility and command handlers.
    canvas_->populate_selection_context_menu =
        [this](QMenu& menu) {
      QHash<QAction*, QPointer<AlignmentPreviewButton>> preview_buttons;
      const auto add_command = [this, &preview_buttons](QMenu& parent, const QString& label,
                                                       AlignmentPreviewButton* button) {
        auto* action = parent.addAction(label);
        action->setEnabled(button->isEnabled());
        action->setToolTip(button->toolTip());
        preview_buttons.insert(action, button);
        connect(action, &QAction::triggered, this,
                [this, button = QPointer<AlignmentPreviewButton>(button)] {
          vecto::ui::run_field_menu_command(canvas_, this, [button] {
            if (button) button->click();
          });
        });
        return action;
      };
      const auto roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
      auto* transform = menu.addMenu(QStringLiteral("Transform"));
      transform->setObjectName(QStringLiteral("CanvasTransformMenu"));
      transform->setEnabled(!roots.empty());
      const auto transform_commands = transform_control_->menu_commands();
      for (std::size_t index = 0; index < transform_commands.size(); ++index) {
        if (index == 2) transform->addSeparator();
        add_command(*transform, transform_commands[index].label, transform_commands[index].button);
      }

      auto* align = menu.addMenu(QStringLiteral("Align"));
      align->setObjectName(QStringLiteral("CanvasAlignMenu"));
      align->setEnabled(!roots.empty());
      auto* selection = align->addMenu(QStringLiteral("Align to Selection"));
      selection->setEnabled(roots.size() >= 2);
      auto* artboard = align->addMenu(QStringLiteral("Align to Artboard"));
      const auto selection_commands = alignment_control_->selection_commands();
      const auto artboard_commands = alignment_control_->artboard_commands();
      for (std::size_t index = 0; index < selection_commands.size(); ++index) {
        add_command(*selection, selection_commands[index].label, selection_commands[index].button);
        add_command(*artboard, artboard_commands[index].label, artboard_commands[index].button);
      }
      auto* distribute = align->addMenu(QStringLiteral("Distribute"));
      distribute->setEnabled(roots.size() >= 3);
      for (const auto& command : alignment_control_->distribute_commands())
        add_command(*distribute, command.label, command.button);
      align->addSeparator();
      add_command(*align, QStringLiteral("Reset Coordinates"), alignment_control_->reset_coordinates_button())
          ->setObjectName(QStringLiteral("CanvasResetCoordinates"));
      menu.addSeparator();
      new MenuHoverPreview(&menu,
          [buttons = std::move(preview_buttons), current = QPointer<AlignmentPreviewButton>{}]
          (QAction* action) mutable {
        const auto button = buttons.value(action);
        if (button == current) return;
        if (current) current->cancelPreview();
        current = button;
        if (current) current->preview();
      });
    };
