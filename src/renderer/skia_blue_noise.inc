// Immutable threshold asset, generated once with toroidal void-and-cluster
// ranking. This operates only on synthetic pattern data, never on source pixels.
sk_sp<SkImage> blue_noise_image() {
  static const auto image = [] {
    constexpr int side = core::kScalarBlueNoiseSide;
    const auto& pixels = core::scalar_blue_noise_tile();
    return SkImages::RasterFromData(SkImageInfo::MakeA8(side,side),
        SkData::MakeWithCopy(pixels.data(),pixels.size()), side);
  }();
  return image;
}
