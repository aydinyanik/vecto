      {"effector.sound.scope", "Rhythm Scope", PropertyType::string},
      {"effector.sound.phrase_bars", "Phrase Length (bars)", PropertyType::number},
#define VECTO_SOUND_SECTION(n) \
      {"effector.sound.section" #n ".enabled", "Section Enabled", PropertyType::boolean}, \
      {"effector.sound.section" #n ".label", "Section Label", PropertyType::string}, \
      {"effector.sound.section" #n ".start", "Start Beat", PropertyType::number}, \
      {"effector.sound.section" #n ".end", "End Beat", PropertyType::number}, \
      {"effector.sound.section" #n ".gain", "Section Gain", PropertyType::number},
      VECTO_SOUND_SECTION(1) VECTO_SOUND_SECTION(2) VECTO_SOUND_SECTION(3) VECTO_SOUND_SECTION(4)
      VECTO_SOUND_SECTION(5) VECTO_SOUND_SECTION(6) VECTO_SOUND_SECTION(7) VECTO_SOUND_SECTION(8)
#undef VECTO_SOUND_SECTION
