      {"effector.sound.pattern.mode", "Pattern", PropertyType::string},
      {"effector.sound.pattern.retrigger", "Retrigger", PropertyType::string},
      {"effector.sound.pattern.random", "Synchronized Random", PropertyType::string},
      {"effector.sound.pattern.steps", "Steps", PropertyType::number},
      {"effector.sound.pattern.pulses", "Pulses", PropertyType::number},
      {"effector.sound.pattern.rotation", "Pattern Rotation", PropertyType::number},
      {"effector.sound.pattern.seed", "Rhythm Seed", PropertyType::number},
      {"effector.sound.pattern.swing", "Swing", PropertyType::number},
      {"effector.sound.pattern.random_amount", "Random Amount", PropertyType::number},
#define VECTO_SOUND_ACCENT(n) {"effector.sound.pattern.accent" #n, "Step " #n " Accent", PropertyType::number},
      VECTO_SOUND_ACCENT(1) VECTO_SOUND_ACCENT(2) VECTO_SOUND_ACCENT(3) VECTO_SOUND_ACCENT(4)
      VECTO_SOUND_ACCENT(5) VECTO_SOUND_ACCENT(6) VECTO_SOUND_ACCENT(7) VECTO_SOUND_ACCENT(8)
      VECTO_SOUND_ACCENT(9) VECTO_SOUND_ACCENT(10) VECTO_SOUND_ACCENT(11) VECTO_SOUND_ACCENT(12)
      VECTO_SOUND_ACCENT(13) VECTO_SOUND_ACCENT(14) VECTO_SOUND_ACCENT(15) VECTO_SOUND_ACCENT(16)
#undef VECTO_SOUND_ACCENT
