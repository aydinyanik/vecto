  // A Field's or Sound Effector's sound settings are fields of its node record;
  // the audio source, envelope and response profiles and beat markers (sound beat
  // records) are written here.
  const auto write_sound = [&](const auto& owner) {
    const SoundObjectIntent& sound = owner;
    stream << ",\n      \"sound_audio_locator\": \"" << escaped(sound.sound_audio.source.locator)
           << "\",\n      \"sound_audio_fingerprint\": \"" << escaped(sound.sound_audio.source.fingerprint) << '"'
           << ",\n      \"sound_audio_relative_path\":" << (sound.sound_audio.source.relative_path ? "true" : "false")
           << ",\n      \"sound_envelope\": ";
    write_profile(stream, document, owner.id, "profile.sound-envelope.point.*.", {}, sound.sound_envelope);
    stream << ",\n      \"sound_response\": ";
    write_profile(stream, document, owner.id, "profile.sound-response.point.*.", {}, sound.sound_response);
    stream << ",\n      \"sound_beats\": ";
    write_record_items(stream, document, AuthoredRecord::sound_beat, owner.id, nullptr, sound.sound_beats);
  };
