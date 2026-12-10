static constexpr char kTransitionShader[] = R"(
uniform shader inputImage;
uniform shader controlMap;
uniform float2 origin, frame, center, direction, mappingOffset, imageSize;
uniform float progress, softness, reveal, reverse, aspect, innerRadius;
uniform float stagger, randomOrder, randomTiming, balance, slideDistance, strokeWidth;
uniform float mapScale, contrast, bias, shapeLimit;
uniform int mode, shape, pattern, ordering, luma, segments, points, columns, rows, seed;
uniform int segmentCount, evenOdd;
uniform float4 edges[128];
uniform float closed[128];
uniform float2 distanceRange;
const float PI = 3.14159265359;

float hash(float2 cell, float salt) {
  int hi = seed / 4096;
  float3 p = fract(float3(cell, salt) * float3(.1031, .1030, .0973) +
    float3(float(seed - hi * 4096), float(hi), float(hi)) * .00137);
  p += dot(p, p.yzx + 33.33);
  return fract((p.x + p.y) * p.z);
}
float2 rotate(float2 p) { return float2(dot(p, direction), dot(p, float2(-direction.y, direction.x))); }
float luminance(half4 c) {
  return c.a > .00001 ? dot(float3(c.rgb) / float(c.a), float3(.2126, .7152, .0722)) : 0;
}
float ordered(float2 cell, float2 count) {
  float n = max(count.x * count.y - 1, 1);
  float value = (cell.y * count.x + cell.x) / n;
  if (ordering == 1) value = 1 - value;
  if (ordering == 2 || ordering == 3) {
    float2 q = abs((cell + .5) / count * 2 - 1);
    value = max(q.x, q.y);
    if (ordering == 3) value = 1 - value;
  }
  if (ordering == 4) value = hash(cell, 1);
  value = mix(value, hash(cell, 1), randomOrder);
  return clamp(value + (hash(cell, 2) - .5) * randomTiming, 0, 1);
}
float customDistance(float2 q) {
  float fillDistance = 1000, lineDistance = 1000, winding = 0;
  for (int i = 0; i < 128; ++i) {
    if (i >= segmentCount) break;
    float2 a = edges[i].xy, b = edges[i].zw, d = b - a;
    float t = clamp(dot(q - a, d) / max(dot(d, d), .00000001), 0, 1);
    float distance = length(q - a - t * d);
    if (closed[i] > .5) {
      fillDistance = min(fillDistance, distance);
      float cross = d.x * (q.y - a.y) - d.y * (q.x - a.x);
      if (a.y <= q.y && b.y > q.y && cross > 0) winding += 1;
      if (a.y > q.y && b.y <= q.y && cross < 0) winding -= 1;
    } else lineDistance = min(lineDistance, distance);
  }
  bool inside = evenOdd != 0 ? mod(abs(winding), 2) > .5 : winding != 0;
  return min(inside ? -fillDistance : fillDistance, lineDistance - strokeWidth * .5);
}
float rank(float2 uv, float2 pixel) {
  float2 q = rotate((uv - center) * frame / min(frame.x, frame.y));
  if (mode == 2) q.x /= aspect;
  float2 mapped = rotate(uv - .5) / mapScale + .5 + mappingOffset;
  float extent = max(abs(direction.x)*frame.x + abs(direction.y)*frame.y, .00001);
  if (mode == 0) return .5 + dot((uv - center)*frame, direction) / extent;
  if (mode == 1) {
    float x = dot((uv - center)*frame, direction) * 2 / extent;
    return abs(x) / (x < 0 ? 1 + balance : 1 - balance);
  }
  if (mode == 2) {
    float d = length(q);
    if (shape == 1) d = max(abs(q.x), abs(q.y));
    if (shape == 2) d = abs(q.x) + abs(q.y);
    if (shape == 3) {
      float sector = PI / float(points);
      float a = abs(mod(atan(q.x, -q.y) + sector, 2 * sector) - sector);
      float radius = innerRadius * sin(sector) /
        max(innerRadius * sin(sector - a) + sin(a), .000001);
      d /= max(radius, .000001);
    }
    if (shape == 4) return (customDistance(q) - distanceRange.x) / max(distanceRange.y - distanceRange.x, .00001);
    return d / shapeLimit;
  }
  if (mode == 3) return fract((atan(q.x, -q.y) / (2 * PI) + 1) * float(segments));
  if (mode == 4) {
    float2 grid = (rotate(uv - .5) + .5) * float2(float(columns), float(rows));
    float2 cell = floor(grid), local = fract(grid);
    if (pattern == 0) return local.x;
    if (pattern == 1) {
      float travel = clamp((rotate(uv - .5) + .5).x, 0, 1);
      return mod(cell.y, 2) < 1 ? travel : 1 - travel;
    }
    if (pattern == 2) return mod(cell.x + cell.y, 2) * .5 + max(abs(local.x * 2 - 1), abs(local.y * 2 - 1)) * .5;
    float delay = ordered(clamp(cell, float2(0), float2(float(columns - 1), float(rows - 1))), float2(float(columns), float(rows)));
    if (pattern == 3) return delay;
    return delay * stagger + local.y * (1 - stagger);
  }
  if (mode == 6) {
    float v = .5 + dot(mapped - .5, float2(1, 0));
    if (luma == 1) v = length(mapped - center) * 1.41421356;
    if (luma == 2) v = luminance(inputImage.eval(origin + mapped * frame));
    if (luma == 3) v = luminance(controlMap.eval(mapped * imageSize));
    return clamp((v - .5) * contrast + .5 + bias, 0, 1);
  }
  // Scalar noise is already a linear 0..1 control value; do not decode it again.
  return clamp(float(controlMap.eval(mapped).r), 0, 1);
}
half4 main(float2 pixel) {
  half4 sourceColor = inputImage.eval(pixel);
  if (progress <= 0) return reveal > .5 ? half4(0) : sourceColor;
  if (progress >= 1) return reveal > .5 ? sourceColor : half4(0);
  float2 uv = (pixel - origin) / frame;
  float feather = max(softness * .5, .65 / min(frame.x, frame.y));
  if (mode == 5) {
    float p = reveal > .5 ? 1 - progress : progress;
    float2 sign = reverse > .5 ? -direction : direction;
    float distance = (abs(direction.x) * frame.x + abs(direction.y) * frame.y) * slideDistance;
    float2 source = pixel - sign * (p * distance);
    float2 sourceUV = (source - origin) / frame;
    float edge = min(min(sourceUV.x, 1 - sourceUV.x), min(sourceUV.y, 1 - sourceUV.y));
    float mask = softness > 0 ? smoothstep(0, feather, edge) : step(0, edge);
    // Feather grows only during travel: the authored endpoint is unmodified.
    mask = mix(1, mask, min(p * 100, 1));
    return inputImage.eval(source) * half(mask);
  }
  float value = clamp(rank(uv, pixel), 0, 1);
  if (reverse > .5) value = 1 - value;
  float edge = mix(-feather, 1 + feather, progress);
  float visible = smoothstep(edge - feather, edge + feather, value);
  if (mode == 3 || (mode == 4 && pattern == 0)) {
    // Feather both ends of a periodic sweep, including the clock's start seam.
    float width = mix(-2*feather,1+2*feather,progress);
    float distance = abs(fract(value-width*.5+.5)-.5);
    visible = smoothstep(width*.5-feather,width*.5+feather,distance);
  }
  return sourceColor * half(reveal > .5 ? 1 - visible : visible);
}
)";
