// Included by authored_properties.cpp: editorial audio clip and video retime
// channels. Writes replace the whole image so its media state stays consistent;
// decoding stores assign in place and the image is validated afterwards.
template <bool Editorial>
const ImageIntent* media_image(const Document& document, const Uuid& owner) noexcept {
  const auto* image = document.raster.find_image(owner);
  if constexpr (Editorial) return image && image->video && image->video->editorial ? image : nullptr;
  else return image && image->video ? image : nullptr;
}
// Assign(image, value) sets the channel and returns false for a value it rejects.
template <bool Editorial, auto Assign, bool Store>
bool assign_media(const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
  const auto* source = media_image<Editorial>(document, owner);
  if (!source) return false;
  if constexpr (Store) {
    return Assign(*document.mutable_find<ImageIntent>(owner), value);
  } else {
    auto image = *source;
    return Assign(image, value) && document.raster.replace_image(owner, image);
  }
}
template <bool Editorial, auto Read, auto Assign>
constexpr AuthoredProperty media_property(std::string_view id, AnimationValueType type, double low, double high,
                                          bool clamp) {
  AuthoredProperty property{id, type, low, high, clamp};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* image = media_image<Editorial>(document, owner);
    if (!image) return std::nullopt;
    return Read(*image);
  };
  property.write = assign_media<Editorial, Assign, false>;
  property.store = assign_media<Editorial, Assign, true>;
  return property;
}

template <std::size_t I>
constexpr AuthoredProperty retime_number_property() {
  return media_property<false,
      [](const ImageIntent& image) -> AnimationValue { return image.video->retime.*kVideoRetimeNumbers[I].member; },
      [](ImageIntent& image, const AnimationValue& value) {
        const auto& spec = kVideoRetimeNumbers[I];
        const double number = std::get<double>(value);
        image.video->retime.*spec.member = spec.integer ? std::round(number) : number;
        return true;
      }>(kVideoRetimeNumbers[I].id, AnimationValueType::number, kVideoRetimeNumbers[I].low,
         kVideoRetimeNumbers[I].high, true);
}
template <std::size_t I>
constexpr AuthoredProperty retime_bool_property() {
  return media_property<false,
      [](const ImageIntent& image) -> AnimationValue { return image.video->retime.*kVideoRetimeBools[I].member; },
      [](ImageIntent& image, const AnimationValue& value) {
        image.video->retime.*kVideoRetimeBools[I].member = std::get<bool>(value);
        return true;
      }>(kVideoRetimeBools[I].id, AnimationValueType::boolean, 0.0, 0.0, false);
}
template <std::size_t I, auto Member>
constexpr AuthoredProperty retime_choice_property() {
  static_assert(kVideoRetimeChoices[I].id == std::array{"retime.mode", "retime.interpolation",
      "retime.quality", "retime.range"}[I]);
  return media_property<false,
      [](const ImageIntent& image) -> AnimationValue {
        return std::string(kVideoRetimeChoices[I].names[static_cast<std::size_t>(image.video->retime.*Member)]);
      },
      [](ImageIntent& image, const AnimationValue& value) {
        const auto& spec = kVideoRetimeChoices[I];
        const auto end = spec.names.begin() + spec.count;
        const auto found = std::ranges::find(spec.names.begin(), end, std::get<std::string>(value));
        if (found == end) return false;
        using Choice = std::remove_cvref_t<decltype(image.video->retime.*Member)>;
        image.video->retime.*Member = static_cast<Choice>(found - spec.names.begin());
        return true;
      }>(kVideoRetimeChoices[I].id, AnimationValueType::text, 0.0, 0.0, false);
}
template <std::size_t... Numbers, std::size_t... Bools>
constexpr std::array<AuthoredProperty, 6 + sizeof...(Numbers) + sizeof...(Bools)> media_properties(
    std::index_sequence<Numbers...>, std::index_sequence<Bools...>) {
  return {{
      media_property<true, [](const ImageIntent& image) -> AnimationValue { return image.video->editorial->gain; },
          [](ImageIntent& image, const AnimationValue& value) {
            image.video->editorial->gain = std::get<double>(value);
            return true;
          }>("clip.gain", AnimationValueType::number, std::numeric_limits<double>::lowest(),
             std::numeric_limits<double>::max(), false),
      media_property<true, [](const ImageIntent& image) -> AnimationValue { return image.video->editorial->muted; },
          [](ImageIntent& image, const AnimationValue& value) {
            image.video->editorial->muted = std::get<bool>(value);
            return true;
          }>("clip.mute", AnimationValueType::boolean, 0.0, 0.0, false),
      retime_choice_property<0, &VideoRetime::mode>(),
      retime_choice_property<1, &VideoRetime::interpolation>(),
      retime_choice_property<2, &VideoRetime::quality>(),
      retime_choice_property<3, &VideoRetime::range>(),
      retime_number_property<Numbers>()...,
      retime_bool_property<Bools>()...,
  }};
}
constexpr auto kMediaProperties = media_properties(std::make_index_sequence<kVideoRetimeNumbers.size()>{},
                                                     std::make_index_sequence<kVideoRetimeBools.size()>{});
