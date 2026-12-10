        // The timing and playback channels are fields of the group record.
        if (type == "artboard-instance") {
          const auto* json = node.member("composition");
          if (!expect_kind(json, Json::Kind::object, "composition", error)) return invalid(error);
          auto& composition = value.composition.emplace();
          if (!read_string(*json, "source", composition.source, error) ||
              (json->member("action") && !read_string(*json, "action", composition.action, error)) ||
              (json->member("dialogue") && !read_string(*json, "dialogue", composition.dialogue, error)) ||
              (json->member("voice") && !read_string(*json, "voice", composition.voice, error)) ||
              (json->member("voice_source") && !read_string(*json, "voice_source", composition.voice_source, error)))
            return invalid(error);
          // Storyboard voice-over (optional; older files have none).
          if (json->member("voice_clip")) {
            std::string clip;
            if (!read_string(*json, "voice_clip", clip, error)) return invalid(error);
            composition.voice_clip = Uuid{clip};
          }
          // Storyboard shot details: { "<group token>": "<choice token>" } for the set groups.
          if (const auto* details = json->member("details")) {
            if (!expect_kind(details, Json::Kind::object, "shot details", error)) return invalid(error);
            for (const auto& [group_token, choice] : details->object) {
              const auto group = std::ranges::find(kShotDetailGroups, std::string_view(group_token), &ShotDetailGroup::token);
              if (group == kShotDetailGroups.end() || choice.kind != Json::Kind::string)
                return invalid("Unknown shot detail: " + group_token);
              const auto index = std::size_t(group - kShotDetailGroups.begin());
              const auto chosen = shot_choice_value(ShotDetail(index), choice.string);
              if (!chosen) return invalid("Unknown shot " + group_token + ": " + choice.string);
              composition.details[index] = *chosen;
            }
          }
        }
