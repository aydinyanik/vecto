          // The sound settings are fields of the node record; the audio source,
          // envelope and response profiles and beat markers are read here.
          if (!read_string(node, "sound_audio_locator", value.sound_audio.source.locator, error) ||
              !read_string(node, "sound_audio_fingerprint", value.sound_audio.source.fingerprint, error))
            return invalid("Invalid Sound audio intent");
          if (node.member("sound_audio_relative_path") &&
              !read_bool(node, "sound_audio_relative_path", value.sound_audio.source.relative_path, error))
            return invalid(error);
          value.sound_envelope.clear();
          value.sound_response.clear();
          if (!read_record_profile(node.member("sound_envelope"), value.sound_envelope, value.id,
                                   "profile.sound-envelope.point.*.") ||
              !read_record_profile(node.member("sound_response"), value.sound_response, value.id,
                                   "profile.sound-response.point.*."))
            return invalid("Invalid Sound profile");
          const auto* beat_map = node.member("sound_beats");
          if (!expect_kind(beat_map, Json::Kind::array, "Sound beats", error) || beat_map->array.size() > kSoundBeatLimit) return invalid("Invalid Sound beat map");
          for (const auto& item : beat_map->array) {
            SoundBeatMarker point;
            if (!read_string(item, "id", point.id, error)) return invalid(error);
            records.push_back({AuthoredRecord::sound_beat, value.id, {point.id}, &item});
            value.sound_beats.push_back(std::move(point));
          }
