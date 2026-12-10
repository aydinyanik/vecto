        if (prepared.field_program.has_type(FieldValueType::vector2) || prepared.echo_fields.has_vector_values)
          channels.position = typed_field_value("effector.position", channels.position).weighted();
        else {
          channels.position.x = field_value("effector.position.x", channels.position.x);
          channels.position.y = field_value("effector.position.y", channels.position.y);
        }
        channels.position_z = field_value("effector.position.z", channels.position_z);
        channels.rotation = field_value("effector.rotation", channels.rotation);
        channels.rotation_x = field_value("effector.rotation.x", channels.rotation_x);
        channels.rotation_y = field_value("effector.rotation.y", channels.rotation_y);
        if (prepared.field_program.has_type(FieldValueType::vector2) || prepared.echo_fields.has_vector_values) {
          if (effector.uniform_scale) channels.scale.y = channels.scale.x;
          channels.scale = typed_field_value("effector.scale", channels.scale).weighted();
        } else {
          channels.scale.x = field_value("effector.scale.x", channels.scale.x);
          channels.scale.y = field_value("effector.scale.y", effector.uniform_scale ? effector.channels.scale.x : channels.scale.y);
        }
        channels.scale_z = field_value("effector.scale.z",
            effector.uniform_scale ? channels.scale.x : channels.scale_z);
        channels.source_offset = field_value("effector.source_offset", channels.source_offset);
        channels.time_offset = field_value("effector.time_offset", channels.time_offset);
        channels.draw_order = field_value("effector.draw_order", channels.draw_order);
        channels.opacity = field_value("effector.opacity", channels.opacity);
        channels.value = field_value("effector.value", channels.value);
        channels.hue = field_value("effector.hue", channels.hue);
        channels.saturation = field_value("effector.saturation", channels.saturation);
        channels.lightness = field_value("effector.lightness", channels.lightness);
