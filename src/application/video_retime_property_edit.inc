        const auto* source = candidate.raster.find_image(id);
        if (!source || !source->video) return failure("Select a video clip");
        auto image = *source;
        auto& retime = image.video->retime;
        if (const auto* spec = video_retime_number(edit.id)) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value)) return failure(std::string(spec->label) + " requires a number");
          const auto edited = std::clamp(edited_number(retime.*spec->member, *value, edit.mode), spec->low, spec->high);
          retime.*spec->member = spec->integer ? std::round(edited) : edited;
        } else if (const auto* flag = video_retime_bool(edit.id)) {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value) return failure(std::string(flag->label) + " requires a Boolean");
          retime.*flag->member = *value;
        } else {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto index = value ? parse_video_retime_choice(edit.id, *value) : std::nullopt;
          if (!index) return failure("Unknown retime option");
          *video_retime_choice_value(retime, edit.id) = *index;
        }
        if (!candidate.raster.replace_image(id, image)) return failure("Invalid retime value");
