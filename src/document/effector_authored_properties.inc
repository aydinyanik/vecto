// Included by authored_properties.cpp: Effector channels outside the procedural
// tables. The sound settings that Fields and Sound Effectors share (effector.sound.*:
// signal, audio source numbers, the four bands, sections, pattern and rhythm), their
// beat markers (effector.sound.beat.*.time), Sampler output and channel, the
// strength of an owner's Effector assignment (effector.assignment.*.strength) and
// Text Effector outputs (effector.text.<field>). A sampled sound or Sampler value is
// kept only when the whole intent stays valid; beat times apply after every other
// sample and are bounded afterwards.

// Whether Fields carry a sound channel (sound_field_property); Sound Effectors carry every one.
struct SoundChannel final {
  bool field{};
};
// The owner's sound settings: a Field's when it carries the channel, else a Sound Effector's.
template <class D>
match_const_t<D, SoundObjectIntent>* sound_owner(D& document, const Uuid& owner, bool field_channel) noexcept {
  if (std::as_const(document).find_field(owner)) {
    match_const_t<D, SoundObjectIntent>* field = find_in<FieldIntent>(document, owner);
    return field_channel ? field : nullptr;
  }
  auto* effector = find_in<EffectorIntent>(document, owner);
  return effector && effector->kind == EffectorKind::sound ? effector : nullptr;
}

// Access(sound) returns the channel's member in a Field's or Sound Effector's settings.
template <auto Access>
AuthoredProperty sound_property(std::string_view id, const SoundChannel& channel) {
  using T = std::remove_cvref_t<decltype(Access(std::declval<SoundObjectIntent&>()))>;
  constexpr bool integer = std::is_enum_v<T> || std::is_same_v<T, std::int64_t>;
  static_assert(integer || std::is_same_v<T, double> || std::is_same_v<T, bool>);
  AuthoredProperty property{id, integer ? AnimationValueType::integer
      : std::is_same_v<T, double> ? AnimationValueType::number : AnimationValueType::boolean};
  property.context = &channel;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* sound = sound_owner(document, owner, static_cast<const SoundChannel*>(binding.property->context)->field);
    if (!sound) return std::nullopt;
    if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>(Access(*sound));
    else return Access(*sound);
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    T member{};
    if constexpr (std::is_enum_v<T>) {
      const auto index = std::get<std::int64_t>(value);
      if (index < 0 || index >= static_cast<std::int64_t>(sound_enum_names<T>().size())) return false;
      member = static_cast<T>(index);
    } else {
      member = std::get<T>(value);
    }
    const bool field_channel = static_cast<const SoundChannel*>(binding.property->context)->field;
    if (!sound_owner(std::as_const(document), owner, field_channel)) return false;
    const auto commit = [&](auto& intent, auto valid) {
      auto candidate = intent;
      Access(candidate) = member;
      if (!valid(candidate)) return false;
      intent = std::move(candidate);
      return true;
    };
    if (auto* field = document.mutable_find<FieldIntent>(owner))
      return commit(*field, [](const FieldIntent& candidate) { return valid_field_intent(candidate); });
    return commit(*document.mutable_find<EffectorIntent>(owner),
                  [](const EffectorIntent& candidate) { return valid_effector_intent(candidate); });
  };
  // Decoding assigns; the whole intent is validated afterwards.
  property.store = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* sound = sound_owner(document, owner, static_cast<const SoundChannel*>(binding.property->context)->field);
    if (!sound) return false;
    if constexpr (std::is_enum_v<T>) {
      const auto index = std::get<std::int64_t>(value);
      if (index < 0 || index >= static_cast<std::int64_t>(sound_enum_names<T>().size())) return false;
      Access(*sound) = static_cast<T>(index);
    } else {
      Access(*sound) = std::get<T>(value);
    }
    return true;
  };
  return property;
}

// Ids and channels built at index time live as long as the index.
std::string_view sound_id(std::string id) {
  static std::deque<std::string> ids;
  return ids.emplace_back(std::move(id));
}
template <auto Access>
void add_sound(std::vector<AuthoredProperty>& result, std::string_view id) {
  static std::deque<SoundChannel> channels;
  result.push_back(sound_property<Access>(id, channels.emplace_back(SoundChannel{sound_field_property(id)})));
}

template <std::size_t I>
constexpr auto kSoundAudioNumberAt = [](auto& sound) -> auto& { return sound.sound_audio.*kSoundAudioNumbers[I].member; };
template <std::size_t Band, std::size_t I>
constexpr auto kSoundBandNumberAt = [](auto& sound) -> auto& {
  return sound_audio_band(sound.sound_audio, Band).*kSoundBandNumbers[I].member;
};
// kSoundBandChoices order: enabled, solo, response, channel, distribution, output,
// pitch_class, normalize, invert.
template <std::size_t Band, std::size_t I>
constexpr auto kSoundBandChoiceAt = [](auto& sound) -> auto& {
  auto& band = sound_audio_band(sound.sound_audio, Band);
  if constexpr (I == 0) return band.enabled;
  else if constexpr (I == 1) return band.solo;
  else if constexpr (I == 2) return band.response;
  else if constexpr (I == 3) return band.channel;
  else if constexpr (I == 4) return band.distribution;
  else if constexpr (I == 5) return band.output;
  else if constexpr (I == 6) return band.pitch_class;
  else if constexpr (I == 7) return band.normalize;
  else return band.invert;
};
template <std::size_t Section, std::size_t I>
constexpr auto kSoundSectionNumberAt = [](auto& sound) -> auto& {
  return sound.sound.structure.sections[Section].*kSoundSectionNumbers[I].member;
};
// kSoundSectionChoices order: enabled, label.
template <std::size_t Section, std::size_t I>
constexpr auto kSoundSectionChoiceAt = [](auto& sound) -> auto& {
  auto& section = sound.sound.structure.sections[Section];
  if constexpr (I == 0) return section.enabled;
  else return section.label;
};
template <std::size_t I>
constexpr auto kSoundPatternIntegerAt = [](auto& sound) -> auto& { return sound.sound.pattern.*kSoundPatternIntegers[I].member; };
template <std::size_t I>
constexpr auto kSoundPatternNumberAt = [](auto& sound) -> auto& { return sound.sound.pattern.*kSoundPatternNumbers[I].member; };
template <std::size_t I>
constexpr auto kSoundAccentAt = [](auto& sound) -> auto& { return sound.sound.pattern.accents[I]; };
// kSoundPatternChoices order: mode, retrigger, random.
template <std::size_t I>
constexpr auto kSoundPatternChoiceAt = [](auto& sound) -> auto& {
  if constexpr (I == 0) return sound.sound.pattern.mode;
  else if constexpr (I == 1) return sound.sound.pattern.retrigger;
  else return sound.sound.pattern.random;
};
template <std::size_t I>
constexpr auto kSoundRhythmNumberAt = [](auto& sound) -> auto& { return sound.sound.*kSoundRhythmNumbers[I].member; };

template <std::size_t Band, std::size_t... I>
void add_sound_band(std::vector<AuthoredProperty>& result, std::index_sequence<I...>) {
  const auto prefix = std::string(kSoundBandPrefixes[Band]);
  (add_sound<kSoundBandNumberAt<Band, I>>(result, sound_id(prefix + std::string(kSoundBandNumbers[I].suffix))), ...);
  [&]<std::size_t... C>(std::index_sequence<C...>) {
    (add_sound<kSoundBandChoiceAt<Band, C>>(result, sound_id(prefix + std::string(kSoundBandChoices[C]))), ...);
  }(std::make_index_sequence<kSoundBandChoices.size()>{});
}
template <std::size_t Section, std::size_t... I>
void add_sound_section(std::vector<AuthoredProperty>& result, std::index_sequence<I...>) {
  const auto prefix = std::string(kSoundSectionPrefixes[Section]);
  (add_sound<kSoundSectionNumberAt<Section, I>>(result, sound_id(prefix + std::string(kSoundSectionNumbers[I].suffix))), ...);
  [&]<std::size_t... C>(std::index_sequence<C...>) {
    (add_sound<kSoundSectionChoiceAt<Section, C>>(result, sound_id(prefix + std::string(kSoundSectionChoices[C]))), ...);
  }(std::make_index_sequence<kSoundSectionChoices.size()>{});
}

// Every sound channel, in visit_sound_property's order.
void append_sound_properties(std::vector<AuthoredProperty>& result) {
  add_sound<[](auto& sound) -> auto& { return sound.sound_signal; }>(result, "effector.sound.signal");
  [&]<std::size_t... I>(std::index_sequence<I...>) {
    (add_sound<kSoundAudioNumberAt<I>>(result, kSoundAudioNumbers[I].id), ...);
  }(std::make_index_sequence<kSoundAudioNumbers.size()>{});
  add_sound<[](auto& sound) -> auto& { return sound.sound_audio.loop; }>(result, "effector.sound.audio.loop");
  [&]<std::size_t... Band>(std::index_sequence<Band...>) {
    (add_sound_band<Band>(result, std::make_index_sequence<kSoundBandNumbers.size()>{}), ...);
  }(std::make_index_sequence<kSoundBandPrefixes.size()>{});
  add_sound<[](auto& sound) -> auto& { return sound.sound.structure.scope; }>(result, "effector.sound.scope");
  add_sound<[](auto& sound) -> auto& { return sound.sound.structure.phrase_bars; }>(result, "effector.sound.phrase_bars");
  [&]<std::size_t... Section>(std::index_sequence<Section...>) {
    (add_sound_section<Section>(result, std::make_index_sequence<kSoundSectionNumbers.size()>{}), ...);
  }(std::make_index_sequence<kSoundSectionPrefixes.size()>{});
  [&]<std::size_t... I>(std::index_sequence<I...>) {
    (add_sound<kSoundPatternIntegerAt<I>>(result, kSoundPatternIntegers[I].id), ...);
  }(std::make_index_sequence<kSoundPatternIntegers.size()>{});
  [&]<std::size_t... I>(std::index_sequence<I...>) {
    (add_sound<kSoundPatternNumberAt<I>>(result, kSoundPatternNumbers[I].id), ...);
  }(std::make_index_sequence<kSoundPatternNumbers.size()>{});
  [&]<std::size_t... I>(std::index_sequence<I...>) {
    (add_sound<kSoundAccentAt<I>>(result, kSoundAccentProperties[I]), ...);
  }(std::make_index_sequence<kSoundAccentProperties.size()>{});
  [&]<std::size_t... I>(std::index_sequence<I...>) {
    (add_sound<kSoundPatternChoiceAt<I>>(result, kSoundPatternChoices[I]), ...);
  }(std::make_index_sequence<kSoundPatternChoices.size()>{});
  add_sound<[](auto& sound) -> auto& { return sound.sound.timing; }>(result, "effector.sound.timing");
  add_sound<[](auto& sound) -> auto& { return sound.sound.item_timing; }>(result, "effector.sound.item_timing");
  add_sound<[](auto& sound) -> auto& { return sound.sound.item_seed; }>(result, "effector.sound.item_seed");
  [&]<std::size_t... I>(std::index_sequence<I...>) {
    (add_sound<kSoundRhythmNumberAt<I>>(result, kSoundRhythmNumbers[I].id), ...);
  }(std::make_index_sequence<kSoundRhythmNumbers.size()>{});
  add_sound<[](auto& sound) -> auto& { return sound.sound.beats_per_bar; }>(result, "effector.sound.beats_per_bar");
  add_sound<[](auto& sound) -> auto& { return sound.sound.unit; }>(result, "effector.sound.unit");
  add_sound<[](auto& sound) -> auto& { return sound.sound.mode; }>(result, "effector.sound.mode");
}

// A beat marker of a Field or Sound Effector, found by id.
constexpr auto kOnSoundBeat = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* sound = sound_owner(document, owner, true);
  decltype(&sound->sound_beats.front()) beat{};
  if (!sound) return beat;
  const auto found = std::ranges::find(sound->sound_beats, binding.ids[0], &SoundBeatMarker::id);
  if (found != sound->sound_beats.end()) beat = &*found;
  return beat;
};
// The first assignment of an existing Effector with the address's id.
constexpr auto kOnSamplerStrength = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* assignments = sampler_assignments_in(document, owner);
  decltype(&assignments->front()) assignment{};
  if (!assignments || !std::as_const(document).find_effector(binding.ids[0])) return assignment;
  const auto found = std::ranges::find(*assignments, binding.ids[0], &EffectorAssignment::effector_id);
  if (found != assignments->end()) assignment = &*found;
  return assignment;
};

// Sampler output and channel, kept only while the Effector stays valid.
template <auto Member>
constexpr AuthoredProperty sampler_choice(std::string_view id, double maximum) {
  AuthoredProperty property{id, AnimationValueType::integer, 0.0, maximum};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* effector = document.find_effector(owner);
    if (!effector || effector->kind != EffectorKind::sampler) return std::nullopt;
    return static_cast<std::int64_t>(effector->*Member);
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto* effector = document.find_effector(owner);
    if (!effector || effector->kind != EffectorKind::sampler) return false;
    auto candidate = *effector;
    candidate.*Member = static_cast<std::remove_cvref_t<decltype(candidate.*Member)>>(std::get<std::int64_t>(value));
    if (!valid_effector_intent(candidate)) return false;
    *document.mutable_find<EffectorIntent>(owner) = std::move(candidate);
    return true;
  };
  // Decoding assigns; the whole intent is validated afterwards.
  property.store = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* effector = document.mutable_find<EffectorIntent>(owner);
    if (!effector || effector->kind != EffectorKind::sampler) return false;
    effector->*Member = static_cast<std::remove_cvref_t<decltype(effector->*Member)>>(std::get<std::int64_t>(value));
    return true;
  };
  return property;
}

// Out-of-range numbers are rejected, not clamped.
constexpr AuthoredProperty rejecting(AuthoredProperty property, SamplePass pass = SamplePass::ordinary) {
  property.clamp = false;
  property.pass = pass;
  return property;
}

constexpr AuthoredProperty kEffectorProperties[]{
    rejecting(located_property<kOnSoundBeat, [](auto& beat) -> auto& { return beat.time; }>(
                  "effector.sound.beat.*.time", -kSoundBeatTimeLimit, kSoundBeatTimeLimit),
              SamplePass::sound_beats),
    rejecting(located_property<kOnSamplerStrength, [](auto& assignment) -> auto& { return assignment.strength; }>(
        "effector.assignment.*.strength", -1.0, 1.0)),
    sampler_choice<&EffectorIntent::sampler_output>("effector.sampler.output", 1.0),
    sampler_choice<&EffectorIntent::sampler_channel>("effector.sampler.channel", 7.0),
};

// A Text Effector output; seeds and caret positions round to whole numbers.
struct TextOutput final {
  const TextEffectorProperty* spec;
  bool whole;
};
std::optional<AnimationValue> read_text_output(const PropertyBinding& binding, const Document& document,
                                               const Uuid& owner) noexcept {
  const auto& spec = *static_cast<const TextOutput*>(binding.property->context)->spec;
  const auto* effector = document.find_effector(owner);
  if (!effector || effector->kind != EffectorKind::text) return std::nullopt;
  const auto found = effector->text_outputs.find(spec.id);
  return std::visit([](const auto& value) -> AnimationValue { return value; },
                    found == effector->text_outputs.end() ? spec.initial : found->second);
}
bool write_text_output(const PropertyBinding& binding, Document& document, const Uuid& owner,
                       const AnimationValue& value) {
  const auto& output = *static_cast<const TextOutput*>(binding.property->context);
  const auto* effector = document.find_effector(owner);
  if (!effector || effector->kind != EffectorKind::text) return false;
  auto next = std::visit([](const auto& v) -> std::optional<TextEffectorValue> {
    using T = std::remove_cvref_t<decltype(v)>;
    if constexpr (std::is_same_v<T, double> || std::is_same_v<T, bool> || std::is_same_v<T, std::string> ||
                  std::is_same_v<T, Color>) return v;
    else return {};
  }, value);
  if (!next) return false;
  if (auto* number = std::get_if<double>(&*next); number && output.whole) *number = std::round(*number);
  if (!valid_text_effector_value(output.spec->id, *next)) return false;
  document.mutable_find<EffectorIntent>(owner)->text_outputs[output.spec->id] = std::move(*next);
  return true;
}
// Every Text Effector output, typed by its initial value; outputs live as long as the index.
void append_text_output_properties(std::vector<AuthoredProperty>& result) {
  static std::deque<TextOutput> outputs;
  constexpr AnimationValueType kTypes[]{AnimationValueType::number, AnimationValueType::boolean,
                                        AnimationValueType::text, AnimationValueType::color};
  for (const auto& spec : text_effector_properties()) {
    const auto& output = outputs.emplace_back(TextOutput{
        &spec, spec.id == "effector.text.content.seed" || spec.id == "effector.text.caret.position"});
    AuthoredProperty property{spec.id, kTypes[spec.initial.index()]};
    property.read = read_text_output;
    property.write = write_text_output;
    property.context = &output;
    result.push_back(property);
  }
}
