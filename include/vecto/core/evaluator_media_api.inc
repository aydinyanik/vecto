  void publish_image(const Document&, std::string, std::shared_ptr<const ImagePixels>);
  // publish_image for each pair in order, with the same results; the document's image
  // content keys are computed once per batch instead of once per published image.
  void publish_images(const Document&,
                      std::span<const std::pair<std::string, std::shared_ptr<const ImagePixels>>>);
  void video_frame_ready(const Document&, const Uuid&);
  [[nodiscard]] std::shared_ptr<const ImagePixels> image_pixels(const ImageIntent&) const;
  [[nodiscard]] ImagePixelResolver image_resolver() const {
    return [this](const ImageIntent& image) { return image_pixels(image); };
  }
  void publish_sound_audio(const Document&, std::string, std::shared_ptr<const SoundAudioData>);
  [[nodiscard]] std::shared_ptr<const SoundAudioData> sound_audio(const SoundAudioSource&) const;
  [[nodiscard]] SoundAudioResolver sound_audio_resolver() const {
    return [this](const SoundAudioSource& source) { return sound_audio(source); };
  }
  // Immutable Drawing Layer appearance for Image Fields and viewport previews.
  [[nodiscard]] std::shared_ptr<const ImagePixels> drawing_field_pixels(const Document&, const Uuid&, double, Rect&) const;
