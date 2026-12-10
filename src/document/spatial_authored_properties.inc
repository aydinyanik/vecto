// Included by authored_properties.cpp: 2.5D transform channels and camera lenses.
bool spatial_owner(const Document& document, const Uuid& owner, bool camera) noexcept {
  return spatial_eligible(document, owner) && (camera_of(document, owner) != nullptr) == camera;
}

template <std::size_t I>
bool spatial_number_carried(const Document& document, const Uuid& owner) noexcept {
  // Cameras keep unit depth scale.
  if constexpr (kSpatialNumbers[I].member == &SpatialTransformIntent::scale_z)
    return spatial_owner(document, owner, false);
  else return spatial_eligible(document, owner);
}

template <std::size_t I>
constexpr AuthoredProperty spatial_number_property() {
  return {kSpatialNumbers[I].id, AnimationValueType::number, kSpatialNumbers[I].minimum,
      kSpatialNumbers[I].maximum, false, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        if (!spatial_number_carried<I>(document, owner)) return std::nullopt;
        return document.transform_of(owner)->spatial.*kSpatialNumbers[I].member;
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        if (!spatial_number_carried<I>(document, owner)) return false;
        document.mutable_transform(owner)->spatial.*kSpatialNumbers[I].member = std::get<double>(value);
        return true;
      }};
}

template <std::size_t I>
constexpr AuthoredProperty camera_number_property() {
  return {kCameraNumbers[I].id, AnimationValueType::number, kCameraNumbers[I].minimum,
      kCameraNumbers[I].maximum, false, kCameraNumbers[I].held,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        if (!spatial_owner(document, owner, true)) return std::nullopt;
        return camera_of(document, owner)->*kCameraNumbers[I].member;
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        if (!spatial_owner(document, owner, true)) return false;
        const double number = std::get<double>(value);
        mutable_camera_of(document, owner)->*kCameraNumbers[I].member =
            kCameraNumbers[I].held ? std::round(number) : number;
        return true;
      }};
}

template <std::size_t... Spatial, std::size_t... Camera>
constexpr std::array<AuthoredProperty, 5 + sizeof...(Spatial) + sizeof...(Camera)> spatial_properties(
    std::index_sequence<Spatial...>, std::index_sequence<Camera...>) {
  return {{
      {kSpatialEnabled, AnimationValueType::boolean, 0.0, 0.0, false, false,
          [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
            if (!spatial_owner(document, owner, false)) return std::nullopt;
            return document.transform_of(owner)->spatial.enabled;
          },
          [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
            if (!spatial_owner(document, owner, false)) return false;
            document.mutable_transform(owner)->spatial.enabled = std::get<bool>(value);
            return true;
          }},
      {kCameraProjection, AnimationValueType::text, 0.0, 0.0, false, false,
          [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
            if (!spatial_owner(document, owner, true)) return std::nullopt;
            return std::string(camera_of(document, owner)->projection == CameraProjection::perspective
                ? "perspective" : "orthographic");
          },
          [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
            const auto& name = std::get<std::string>(value);
            if (!spatial_owner(document, owner, true) || (name != "perspective" && name != "orthographic"))
              return false;
            mutable_camera_of(document, owner)->projection =
                name == "perspective" ? CameraProjection::perspective : CameraProjection::orthographic;
            return true;
          }},
      {kCameraDepthOfField, AnimationValueType::boolean, 0.0, 0.0, false, false,
          [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
            if (!spatial_owner(document, owner, true)) return std::nullopt;
            return camera_of(document, owner)->depth_of_field;
          },
          [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
            if (!spatial_owner(document, owner, true)) return false;
            mutable_camera_of(document, owner)->depth_of_field = std::get<bool>(value);
            return true;
          }},
      {kCameraLensModel, AnimationValueType::text, 0.0, 0.0, false, false,
          [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
            if (!spatial_owner(document, owner, true)) return std::nullopt;
            return std::string(lens_model_id(camera_of(document, owner)->lens_model));
          },
          [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
            const auto model = lens_model_of_id(std::get<std::string>(value));
            if (!spatial_owner(document, owner, true) || !model) return false;
            mutable_camera_of(document, owner)->lens_model = *model;
            return true;
          }},
      {kCameraBokeh, AnimationValueType::text, 0.0, 0.0, false, false,
          [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
            if (!spatial_owner(document, owner, true)) return std::nullopt;
            return std::string(camera_of(document, owner)->bokeh == CameraBokeh::aperture
                ? kCameraBokehAperture : kCameraBokehGaussian);
          },
          [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
            const auto& name = std::get<std::string>(value);
            if (!spatial_owner(document, owner, true) || (name != kCameraBokehGaussian && name != kCameraBokehAperture))
              return false;
            mutable_camera_of(document, owner)->bokeh =
                name == kCameraBokehAperture ? CameraBokeh::aperture : CameraBokeh::gaussian;
            return true;
          }},
      spatial_number_property<Spatial>()...,
      camera_number_property<Camera>()...,
  }};
}
constexpr auto kSpatialProperties = spatial_properties(std::make_index_sequence<kSpatialNumbers.size()>{},
                                                     std::make_index_sequence<kCameraNumbers.size()>{});
