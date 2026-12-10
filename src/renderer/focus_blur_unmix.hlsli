// Focus Blur (DOF-R1): edge unmixing into two fragments per pixel. Spliced into
// focus_blur_compute.hlsl by tools/generate_color_simplify_shader.py.
// ---------------------------------------------------------------- edge unmixing
// A 16 x 16 tile with a 4-pixel apron (the largest search radius) in groupshared
// memory. Log depth is the clustering variable; invalid depth is marked below -1e30.
static const int APRON = 4;
static const int TILE = 16 + 2 * APRON;
groupshared float tileLw[TILE * TILE];
groupshared float4 tileColor[TILE * TILE];
groupshared float tileCover[TILE * TILE];

void loadTile(uint2 group, uint thread) {
  int2 origin = int2(group * 16) - APRON;
  for (uint k = thread; k < uint(TILE * TILE); k += 256) {
    int2 q = origin + int2(k % TILE, k / TILE);
    float lw = -1e31;
    float4 color = 0;
    if (inside(q)) {
      float z;
      if (depthOf(depthRenderAt(uint2(q)), z)) lw = log2(wOf(z));
      color = beautyAt(uint2(q));
    }
    tileLw[k] = lw;
    tileColor[k] = color;
    tileCover[k] = lw > -1e30 ? pixelCoverage(uint2(q)) : 0.0;
  }
}
uint tileIndex(int2 local) { return uint((local.y + APRON) * TILE + local.x + APRON); }
// A premultiplied colour at full coverage of the image (unchanged inside it).
float4 surfaceColor(uint k) { return tileColor[k] / tileCover[k]; }

float alphaFromDepth(float w, float wNear, float wFar, uint convention, float t) {
  if (convention == CONVENTION_ALIASED) return t >= 0.5 ? 1.0 : 0.0;
  if (convention == CONVENTION_W) return saturate((w - wFar) / (wNear - wFar));
  float z = 1.0 / w, zNear = 1.0 / wNear, zFar = 1.0 / wFar;
  return saturate((zFar - z) / (zFar - zNear));
}

// The nearer part's depth in a pixel that mixes it with the farther surface at
// share `alpha`, under the detected convention: the pixel's own depth when pure, so
// slopes survive, and the nearer surface (not the mix) at an edge. Kept within 1 %
// of the span between the pixel and the window's nearer surface.
float nearDepthFromMix(float w, float wNear, float wFar, uint convention, float alpha) {
  float solved = w;
  if (convention == CONVENTION_W) solved = (w - (1.0 - alpha) * wFar) / alpha;
  else if (convention == CONVENTION_Z) solved = alpha / (1.0 / w - (1.0 - alpha) / wFar);
  float low = min(w, wNear) / 1.01, high = max(w, wNear) * 1.01;
  return solved > 0.0 && alpha > 1.0 / 64.0 ? clamp(solved, low, high) : wNear;
}

// Two fragments per pixel. Surfaces are the two strongest modes of the log-depth
// histogram with a valley between them, so overshoot from negative-lobe filters
// is classified as ringing instead of becoming a phantom surface. The share of the
// nearer surface comes from colour (two-colour matting) where the colours differ
// and from the detected depth-mixing convention where they do not. Edge
// membership is soft in the depth ratio, so the result is continuous in the data.
void unmix(uint2 p, int2 local) {
  uint i = indexOf(p);
  Fragment f;
  f.back = 0;
  f.alphaF = 1;
  f.flags = 0;
  f.wF = 0;
  f.wB = 0;
  float lwP = tileLw[tileIndex(local)];
  if (lwP < -1e30) { storeFragment(i, f); return; }
  float wP = exp2(lwP);
  f.flags = FRAG_VALID;
  f.wF = wP;
  f.wB = wP;
  int radius = int(store.Load(STAT_RADIUS));
  float lo = lwP, hi = lwP;
  for (int y = -radius; y <= radius; ++y)
    for (int x = -radius; x <= radius; ++x) {
      float lw = tileLw[tileIndex(local + int2(x, y))];
      if (lw < -1e30) continue;
      lo = min(lo, lw);
      hi = max(hi, lw);
    }
  if (hi - lo < EDGE_RATIO_LOW) { storeFragment(i, f); return; }
  uint counts[16];
  for (uint b = 0; b < 16; ++b) counts[b] = 0;
  uint total = 0;
  float binScale = 15.999 / (hi - lo);
  for (int y2 = -radius; y2 <= radius; ++y2)
    for (int x2 = -radius; x2 <= radius; ++x2) {
      float lw = tileLw[tileIndex(local + int2(x2, y2))];
      if (lw >= -1e30) {
        ++counts[uint((lw - lo) * binScale)];
        ++total;
      }
    }
  // A surface fills a real share of the window; anti-aliased mixtures and filter
  // rings are sparse and never form one.
  uint surfaceCount = max(2u, uint(ceil(0.12 * float(total))));
  uint peakA = 0;
  for (uint b2 = 1; b2 < 16; ++b2) if (counts[b2] > counts[peakA]) peakA = b2;
  uint peakB = NONE;
  float valleyRatio = 1;
  for (uint c = 0; c < 16; ++c) {
    if (c + 1 >= peakA && c <= peakA + 1) continue;
    uint valley = 0xffffffff;
    for (uint v = min(c, peakA) + 1; v < max(c, peakA); ++v) valley = min(valley, counts[v]);
    float ratio = float(valley) / float(max(1u, min(counts[c], counts[peakA])));
    // Keep the index valid when the sentinel branch is evaluated eagerly.
    if (counts[c] >= surfaceCount && ratio <= 0.6 &&
        (peakB == NONE || counts[c] > counts[min(peakB, 15u)])) {
      peakB = c;
      valleyRatio = ratio;
    }
  }
  if (peakB == NONE || counts[peakA] < surfaceCount) { storeFragment(i, f); return; }
  uint nearBin = max(peakA, peakB), farBin = min(peakA, peakB);
  // Refined surface depths and colours from the pure samples of each mode.
  float sumNear = 0, sumFar = 0, countNear = 0, countFar = 0;
  for (int y3 = -radius; y3 <= radius; ++y3)
    for (int x3 = -radius; x3 <= radius; ++x3) {
      float lw = tileLw[tileIndex(local + int2(x3, y3))];
      if (lw < -1e30) continue;
      int bin = int((lw - lo) * binScale);
      if (abs(bin - int(nearBin)) <= 1) { sumNear += lw; ++countNear; }
      if (abs(bin - int(farBin)) <= 1) { sumFar += lw; ++countFar; }
    }
  float lwNear = sumNear / countNear, lwFar = sumFar / countFar;
  float separation = lwNear - lwFar;
  float membership = smoothstep(EDGE_RATIO_LOW, EDGE_RATIO_HIGH, separation) * smoothstep(0.6, 0.3, valleyRatio);
  if (membership <= 0.0) { storeFragment(i, f); return; }
  // Each sample's squared distance to the nearest sample of the other surface: the
  // colour band of the pixel filter lies within the measured band half-width of it.
  float band = 0.5 * float(store.Load(STAT_COLOR_WIDTH)) + 0.5;
  float bandSquared = band * band;
  float4 colorNear = 0, colorFar = 0, colorNearAll = 0, colorFarAll = 0;
  float weightNear = 0, weightFar = 0, weightNearAll = 0, weightFarAll = 0, wNearSum = 0, wFarSum = 0;
  float depthWeightNear = 0, depthWeightFar = 0;
  float opposite = 1e30;  // the pixel's own distance to the other surface
  for (int y4 = -radius; y4 <= radius; ++y4)
    for (int x4 = -radius; x4 <= radius; ++x4) {
      uint k = tileIndex(local + int2(x4, y4));
      float lw = tileLw[k];
      if (lw < -1e30) continue;
      float t = (lw - lwFar) / separation;
      // Rings beyond either surface (|t - 0.5| > 0.65) carry filter overshoot: not a pure colour.
      bool near = t >= 0.85 && t <= 1.15, far = t <= 0.15 && t >= -0.15;
      if (!near && !far) continue;
      float nearest = 1e30;
      for (int y5 = -radius; y5 <= radius; ++y5)
        for (int x5 = -radius; x5 <= radius; ++x5) {
          float other = tileLw[tileIndex(local + int2(x5, y5))];
          if (other < -1e30) continue;
          float u = (other - lwFar) / separation;
          if (near ? u < 0.5 : u >= 0.5) nearest = min(nearest, float((x5 - x4) * (x5 - x4) + (y5 - y4) * (y5 - y4)));
        }
      if (x4 == 0 && y4 == 0) opposite = nearest;
      // Surfaces are matched at full coverage: a sample the image covers only
      // partly (the raster's last row and column) counts by its coverage.
      float4 surface = surfaceColor(k);
      float weight = tileCover[k] / (1.0 + float(x4 * x4 + y4 * y4));
      // Surface colours come from samples outside the band when there are any.
      // Otherwise (a surface thinner than the band, such as a narrow gap between
      // objects) the samples farthest from the other surface decide: they carry
      // the least of its filtered light.
      bool clean = nearest > bandSquared;
      float spillFree = weight * nearest * nearest;
      if (near) {
        wNearSum += exp2(lw) * weight;
        depthWeightNear += weight;
        colorNearAll += surface * spillFree;
        weightNearAll += spillFree;
        if (clean) { colorNear += surface * weight; weightNear += weight; }
      } else {
        wFarSum += exp2(lw) * weight;
        depthWeightFar += weight;
        colorFarAll += surface * spillFree;
        weightFarAll += spillFree;
        if (clean) { colorFar += surface * weight; weightFar += weight; }
      }
    }
  if (depthWeightNear <= 0.0 || depthWeightFar <= 0.0) { storeFragment(i, f); return; }
  float wNear = wNearSum / depthWeightNear, wFar = wFarSum / depthWeightFar;
  colorNear = weightNear > 0.0 ? colorNear / weightNear : colorNearAll / max(weightNearAll, 1e-30);
  colorFar = max(weightFar > 0.0 ? colorFar / weightFar : colorFarAll / max(weightFarAll, 1e-30), 0.0);
  colorFar.a = min(colorFar.a, 1.0);
  float tP = (lwP - lwFar) / separation;
  float4 colorP = surfaceColor(tileIndex(local));
  float4 span = colorNear - colorFar;
  float contrast = dot(span, span);
  float alphaColor = contrast > 1e-8 ? saturate(dot(colorP - colorFar, span) / contrast) : 0.5;
  float reference = max(max(luminance(colorNear), luminance(colorFar)), 0.0) + 0.05;
  float colorTrust = smoothstep(0.02, 0.08, sqrt(contrast) / reference);
  // The matte holds only for a pixel that is a blend of the two colours. A textured surface
  // breaks that: a lit rim brighter than both projects past the far colour and would read as
  // no coverage at all, leaving a defocused object's rim sharp on the surface behind it.
  // Where the colours do not explain the pixel, the depth decides.
  float4 unexplained = colorP - (colorFar + alphaColor * span);
  float misfit = contrast > 1e-8 ? sqrt(dot(unexplained, unexplained) / contrast) : 0.0;
  colorTrust *= smoothstep(MATTE_MISFIT_HIGH, MATTE_MISFIT_LOW, misfit);
  f.flags |= FRAG_EDGE;
  f.wB = wFar;
  // The back part at the pixel's own coverage, so F_col + (1 - alpha_F) C_B is the pixel.
  f.back = colorFar * tileCover[tileIndex(local)];
  uint seed = membership > 0.5 ? FRAG_SEED1 : 0;
  // Within the colour band a depth-pure pixel still mixes both surfaces when the
  // beauty was filtered wider than the depth pass (or the depth is point sampled).
  bool inBand = opposite <= bandSquared;
  if (inBand) f.flags |= FRAG_BAND;
  // A pixel filter blends a pixel at most half across an edge on either side, less with distance
  // from it. So a depth-pure pixel stays mostly its own surface whatever its colour resembles.
  float edgeCertainty = saturate((sqrt(opposite) - 0.5) / max(band - 0.5, 1e-3));
  if (tP >= 0.85) {
    float alpha = inBand ? max(lerp(1.0, alphaColor, colorTrust), 0.5 + 0.5 * edgeCertainty) : 1.0;
    f.flags |= alpha < 1.0 ? FRAG_MIXED | seed : FRAG_PURE_F | seed;
    f.alphaF = lerp(1.0, alpha, membership);
    // Inside the band a depth this close to the near surface is itself a mix of the two, even
    // where the colours say the pixel is all near surface. Solving it keeps a rim pixel at its
    // surface's depth, so a layer cut near that depth does not take it off its surface.
    float depthShare = inBand ? alphaFromDepth(wP, wNear, wFar, store.Load(STAT_CONVENTION), tP) : 1.0;
    f.wF = nearDepthFromMix(wP, wNear, wFar, store.Load(STAT_CONVENTION), min(f.alphaF, depthShare));
    storeFragment(i, f);
    return;
  }
  if (tP <= 0.15) {
    float alpha = inBand ? min(lerp(0.0, alphaColor, colorTrust), 0.5 - 0.5 * edgeCertainty) * membership : 0.0;
    if (alpha <= 1.0 / 1024.0) {
      f.flags |= FRAG_PURE_B;
      f.back = 0;
      f.wB = wP;
    } else {
      // The nearer surface's filtered light spills onto this farther pixel.
      f.flags |= FRAG_MIXED | seed;
      f.alphaF = alpha;
      f.wF = wNear;
      f.wB = wP;
    }
    storeFragment(i, f);
    return;
  }
  float alphaDepth = alphaFromDepth(wP, wNear, wFar, store.Load(STAT_CONVENTION), tP);
  float alpha = lerp(alphaDepth, alphaColor, colorTrust);
  f.alphaF = lerp(1.0, alpha, membership);
  f.wF = lerp(wP, wNear, membership);
  f.flags |= FRAG_MIXED | seed;
  storeFragment(i, f);
}

