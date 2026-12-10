// Procedural Noise (SG_OP_SCALAR_NOISE): the volume noise families, split out of
// shader_program.glsl (which declares sgnSample). tools/shader_graph/generate_materials.py appends
// this file after shader_program.glsl, and particle_material.glsl includes it after it.

// Procedural Noise (SG_OP_SCALAR_NOISE): the volume noise families. GLSL twin of
// include/vecto/core/shader_noise_volume.hpp, which holds the record layout; both follow the
// particle kernels' turbulence.glsl / noise_families.glsl.
float sgnF(uint i) {
    return sgComponent(sgPool(i >> 2u), i);
}

int sgnCell(float v) {
    return int(clamp(floor(v), -2147483520.0, 2147483520.0));
}

ivec3 sgnFloor(vec3 p) {
    return ivec3(sgnCell(p.x), sgnCell(p.y), sgnCell(p.z));
}

uint sgnMix(uint n) {
    n ^= n >> 16u;
    n *= 0x7feb352du;
    n ^= n >> 15u;
    n *= 0x846ca68bu;
    return n ^ (n >> 16u);
}

uint sgnHash(ivec3 p, uint seed) {
    return sgnMix(uint(p.x) * 0x1f123bb5u ^ uint(p.y) * 0x5f356495u ^ seed ^ uint(p.z) * 0x9e3779b9u);
}

float sgnUnit(ivec3 p, uint seed, uint salt) {
    return (float(sgnHash(p, seed ^ salt)) + 0.5) / 4294967296.0;
}

vec3 sgnFeature(ivec3 p, uint seed) {
    return vec3(p) + vec3(sgnUnit(p, seed, 0x51ed270bu), sgnUnit(p, seed, 0x1b873593u), sgnUnit(p, seed, 0x68bc21ebu));
}

vec3 sgnGradient(ivec3 p, uint seed) {
    switch (sgnHash(p, seed) % 12u) {
        case 0u: return vec3(1.0, 1.0, 0.0);
        case 1u: return vec3(-1.0, 1.0, 0.0);
        case 2u: return vec3(1.0, -1.0, 0.0);
        case 3u: return vec3(-1.0, -1.0, 0.0);
        case 4u: return vec3(1.0, 0.0, 1.0);
        case 5u: return vec3(-1.0, 0.0, 1.0);
        case 6u: return vec3(1.0, 0.0, -1.0);
        case 7u: return vec3(-1.0, 0.0, -1.0);
        case 8u: return vec3(0.0, 1.0, 1.0);
        case 9u: return vec3(0.0, -1.0, 1.0);
        case 10u: return vec3(0.0, 1.0, -1.0);
    }
    return vec3(0.0, -1.0, -1.0);
}

vec3 sgnFade3(vec3 t) {
    return vec3(sgFade(t.x), sgFade(t.y), sgFade(t.z));
}

// Smooth fBm (value) and Perlin lattice noise on the skewed volume lattice.
float sgnLattice(vec3 p, uint seed, bool perlin) {
    float xy = p.x + p.y;
    float offset = xy * -0.21132486540518711775;
    float wz = p.z * 0.57735026918962576451;
    p = vec3(p.x + offset + wz, p.y + offset + wz, -xy * 0.57735026918962576451 + wz);
    ivec3 cell = sgnFloor(p);
    vec3 f = p - floor(p);
    vec3 u = sgnFade3(f);
    float result = 0.0;
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                ivec3 corner = cell + ivec3(i, j, k);
                uint hash = sgnHash(corner, seed);
                float value = (float(hash) + 0.5) / 4294967296.0 * 2.0 - 1.0;
                if (perlin) {
                    value = dot(sgnGradient(corner, seed), f - vec3(i, j, k)) / 1.5;
                }
                result += value * (i != 0 ? u.x : 1.0 - u.x) * (j != 0 ? u.y : 1.0 - u.y) * (k != 0 ? u.z : 1.0 - u.z);
            }
        }
    }
    return clamp(result, -1.0, 1.0);
}

float sgnSimplexCorner(ivec3 cell, ivec3 delta, vec3 f, float offset, uint seed) {
    vec3 d = f - vec3(delta) + vec3(offset);
    float t = 0.6 - dot(d, d);
    return t > 0.0 ? t * t * t * t * dot(sgnGradient(cell + delta, seed), d) : 0.0;
}

float sgnSimplex(vec3 p, uint seed) {
    ivec3 cell = sgnFloor(p + (p.x + p.y + p.z) / 3.0);
    vec3 f = p - vec3(cell) + float(cell.x + cell.y + cell.z) / 6.0;
    ivec3 a;
    ivec3 b;
    if (f.x >= f.y) {
        if (f.y >= f.z) {
            a = ivec3(1, 0, 0);
            b = ivec3(1, 1, 0);
        } else if (f.x >= f.z) {
            a = ivec3(1, 0, 0);
            b = ivec3(1, 0, 1);
        } else {
            a = ivec3(0, 0, 1);
            b = ivec3(1, 0, 1);
        }
    } else {
        if (f.y < f.z) {
            a = ivec3(0, 0, 1);
            b = ivec3(0, 1, 1);
        } else if (f.x < f.z) {
            a = ivec3(0, 1, 0);
            b = ivec3(0, 1, 1);
        } else {
            a = ivec3(0, 1, 0);
            b = ivec3(1, 1, 0);
        }
    }
    float total = sgnSimplexCorner(cell, ivec3(0), f, 0.0, seed) + sgnSimplexCorner(cell, a, f, 1.0 / 6.0, seed) +
                  sgnSimplexCorner(cell, b, f, 1.0 / 3.0, seed) + sgnSimplexCorner(cell, ivec3(1), f, 0.5, seed);
    return clamp(32.0 * total, -1.0, 1.0);
}

float sgnMetric(vec3 d, float metric, float exponent) {
    vec3 a = abs(d);
    if (metric == 0.0) {
        return length(d);
    }
    if (metric == 1.0) {
        return a.x + a.y + a.z;
    }
    if (metric == 2.0) {
        return max(a.x, max(a.y, a.z));
    }
    return pow(pow(a.x, exponent) + pow(a.y, exponent) + pow(a.z, exponent), 1.0 / exponent);
}

float sgnSignedDistance(float d, float bound) {
    return 2.0 * clamp(d / bound, 0.0, 1.0) - 1.0;
}

void sgnSpan(vec3 p, float reach, ivec3 cell, int radius, out ivec3 low, out ivec3 high) {
    low = max(sgnFloor(p - reach), cell - radius);
    high = min(sgnFloor(p + reach), cell + radius);
}

bool sgnWithinOne(ivec3 q, ivec3 center) {
    return all(lessThanEqual(abs(q - center), ivec3(1)));
}

float sgnCellular(vec3 p, uint seed, uint settings) {
    float outputMode = sgnF(settings);
    float metric = sgnF(settings + 1u);
    float exponent = sgnF(settings + 2u);
    float smoothness = sgnF(settings + 3u);
    ivec3 cell = sgnFloor(p);
    ivec3 winner = ivec3(0);
    vec3 feature = vec3(0.0);
    float first = 1e30;
    float second = 1e30;
    ivec3 low = cell - 1;
    ivec3 high = cell + 1;
    int radius = 3;
    // Inner neighbors first, then the exact bounded outer shell, preserving the CPU tie order.
    for (int pass = 0; pass < 2; ++pass) {
        for (int k = low.z; k <= high.z; ++k) {
            for (int j = low.y; j <= high.y; ++j) {
                for (int i = low.x; i <= high.x; ++i) {
                    ivec3 q = ivec3(i, j, k);
                    if (pass == 1 && sgnWithinOne(q, cell)) {
                        continue;
                    }
                    vec3 f = sgnFeature(q, seed);
                    float d = sgnMetric(f - p, metric, exponent);
                    if (d < first) {
                        second = first;
                        first = d;
                        winner = q;
                        feature = f;
                    } else if (d < second) {
                        second = d;
                    }
                }
            }
        }
        sgnSpan(p, second, cell, radius, low, high);
    }
    float bound = metric == 0.0 ? sqrt(3.0) : metric == 1.0 ? 3.0 : metric == 2.0 ? 1.0 : pow(3.0, 1.0 / exponent);
    float secondBound = 2.0 * bound;
    if (outputMode == 0.0) {
        return sgnSignedDistance(first, bound);
    }
    if (outputMode == 1.0) {
        return sgnSignedDistance(second, secondBound);
    }
    if (outputMode == 2.0) {
        return sgnSignedDistance(second - first, secondBound);
    }
    if (outputMode == 4.0) {
        return 2.0 * sgnUnit(winner, seed, 0x7f4a7c15u) - 1.0;
    }
    if (outputMode == 3.0) {
        float s = smoothness * bound;
        float delta = max(s - (second - first), 0.0);
        return sgnSignedDistance(max(0.0, first - (s > 0.0 ? delta * delta / (4.0 * s) : 0.0)), bound);
    }
    bool edge = outputMode == 5.0;
    ivec3 center = edge ? cell : winner;
    vec3 a = feature - p;
    float result = 1e30;
    low = center - 1;
    high = center + 1;
    for (int pass = 0; pass < 2; ++pass) {
        for (int k = low.z; k <= high.z; ++k) {
            for (int j = low.y; j <= high.y; ++j) {
                for (int i = low.x; i <= high.x; ++i) {
                    ivec3 q = ivec3(i, j, k);
                    if (all(equal(q, winner)) || (pass == 1 && sgnWithinOne(q, center))) {
                        continue;
                    }
                    vec3 f = sgnFeature(q, seed);
                    if (edge) {
                        vec3 b = f - p;
                        float separation = length(b - a);
                        if (separation > 1e-12) {
                            result = min(result, (dot(b, b) - dot(a, a)) / (2.0 * separation));
                        }
                    } else {
                        result = min(result, sgnMetric(f - feature, metric, exponent));
                    }
                }
            }
        }
        if (edge && result <= 0.0) {
            break;
        }
        sgnSpan(edge ? p : feature, edge ? length(a) + 2.0 * result : result, center, edge ? 6 : radius, low, high);
    }
    if (edge) {
        return sgnSignedDistance(max(0.0, result), bound * 1.5);
    }
    return sgnSignedDistance(result * 0.5, bound);
}

float sgnBoxCell(ivec3 cell, uint seed, float w) {
    float a = 2.0 * sgnUnit(cell, seed, 0u) - 1.0;
    float b = 2.0 * sgnUnit(cell + ivec3(0, 0, 1), seed, 0u) - 1.0;
    float value = mix(a, b, w);
    float major = max(w, 1.0 - w);
    float minor = min(w, 1.0 - w);
    if (abs(value) <= major - minor) {
        return value / major;
    }
    float tail = 1.0 - abs(value);
    return sign(value) * (1.0 - tail * tail / (4.0 * major * minor));
}

// White (9), Box (10), Sparse (11) and Ripple (12).
float sgnExtended(vec3 p, uint seed, uint settings, int family) {
    ivec3 cell = sgnFloor(p);
    if (family == 9) {
        // Canonicalize signed zero exactly as the CPU's float-bit coordinate hash.
        ivec3 bits = ivec3(floatBitsToInt(p.x == 0.0 ? 0.0 : p.x), floatBitsToInt(p.y == 0.0 ? 0.0 : p.y),
                           floatBitsToInt(p.z == 0.0 ? 0.0 : p.z));
        return 2.0 * sgnUnit(bits, seed, 0u) - 1.0;
    }
    float boxSoftness = sgnF(settings + 4u);
    float spotDensity = sgnF(settings + 5u);
    float spotRadius = sgnF(settings + 6u);
    float spotSoftness = sgnF(settings + 7u);
    float rippleSpacing = sgnF(settings + 8u);
    float rippleDamping = sgnF(settings + 9u);
    float ripplePhase = sgnF(settings + 10u);
    if (family == 10) {
        float w = fract(p.z);
        if (boxSoftness == 0.0) {
            return sgnBoxCell(cell, seed, w);
        }
        vec2 q = p.xy - 0.5;
        vec2 t = clamp((fract(q) - 0.5) / boxSoftness + 0.5, 0.0, 1.0);
        vec2 u = vec2(sgFade(t.x), sgFade(t.y));
        ivec2 base = ivec2(sgnCell(q.x), sgnCell(q.y));
        float value = 0.0;
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                value += sgnBoxCell(ivec3(base + ivec2(i, j), cell.z), seed, w) * (i != 0 ? u.x : 1.0 - u.x) *
                         (j != 0 ? u.y : 1.0 - u.y);
            }
        }
        return value;
    }
    bool spots = family == 11;
    int radius = spots ? 1 : 2;
    float value = 0.0;
    float weightSum = 0.0;
    for (int k = cell.z - radius; k <= cell.z + radius; ++k) {
        for (int j = cell.y - radius; j <= cell.y + radius; ++j) {
            for (int i = cell.x - radius; i <= cell.x + radius; ++i) {
                ivec3 q = ivec3(i, j, k);
                vec3 d = p - sgnFeature(q, seed);
                if (spots) {
                    if (sgnUnit(q, seed, 0x967a889bu) >= spotDensity) {
                        continue;
                    }
                    float reach = length(d) / spotRadius;
                    float edge = spotSoftness > 0.0 ? sgFade(clamp((1.0 - reach) / spotSoftness, 0.0, 1.0))
                                                    : (reach < 1.0 ? 1.0 : 0.0);
                    value = max(value, edge);
                    continue;
                }
                float reach = length(d);
                if (reach >= 2.0) {
                    continue;
                }
                float weight = exp(-rippleDamping * reach) * sgFade(1.0 - reach / 2.0);
                float phase = 6.283185307179586 * (reach / rippleSpacing - (ripplePhase - roundEven(ripplePhase)));
                value += weight * cos(phase);
                weightSum += weight;
            }
        }
    }
    if (spots) {
        return 2.0 * value - 1.0;
    }
    return weightSum > 1e-12 ? value / weightSum : 0.0;
}

// Gabor (phasor false) and Phasor (true). Phasor weighting: Copyright (c) 2025 Rune Skovbo
// Johansen, MPL-2.0, https://mozilla.org/MPL/2.0/ (Phacelle, https://www.shadertoy.com/view/t3KczR).
float sgnKernel(vec3 p, uint seed, uint settings, bool phasor) {
    float bandwidth = sgnF(settings + 12u);
    float frequency = sgnF(settings + 13u);
    float anisotropy = sgnF(settings + 14u);
    float angle = radians(sgnF(settings + 15u));
    float normalization = sgnF(settings + 16u);
    float phasorPhase = sgnF(settings + 17u);
    float c = cos(angle);
    float s = sin(angle);
    float reach = 3.0 * bandwidth;
    float a2 = anisotropy * anisotropy;
    vec3 extent = reach * vec3(sqrt(c * c + s * s / a2), sqrt(s * s + c * c / a2), 1.0);
    ivec3 cell = sgnFloor(p);
    int radius = int(ceil(min(reach, 1.0e6))) + 1;
    ivec3 low = max(sgnFloor(p - extent), cell - radius);
    ivec3 high = min(sgnFloor(p + extent), cell + radius);
    float real = 0.0;
    float imag = 0.0;
    float weights = 0.0;
    for (int k = low.z; k <= high.z; ++k) {
        for (int j = low.y; j <= high.y; ++j) {
            for (int i = low.x; i <= high.x; ++i) {
                ivec3 q = ivec3(i, j, k);
                vec3 d = p - sgnFeature(q, seed);
                float along = c * d.x + s * d.y;
                float across = -s * d.x + c * d.y;
                float squared = (along * along + across * across * a2 + d.z * d.z) / (bandwidth * bandwidth);
                if (squared >= 9.0) {
                    continue;
                }
                float shift = phasor ? phasorPhase - roundEven(phasorPhase) : 0.0;
                float phase = 6.283185307179586 * (frequency * along + sgnUnit(q, seed, 0x967a889bu) + shift);
                if (phasor) {
                    float w = max(0.0, exp(-0.5 * squared) - exp(-4.5));
                    real += w * cos(phase);
                    imag += w * sin(phase);
                    weights += w;
                } else {
                    float r = sqrt(squared);
                    real += exp(-3.141592653589793 * squared) * (r <= 2.5 ? 1.0 : sgFade((3.0 - r) / 0.5)) * cos(phase);
                }
            }
        }
    }
    if (phasor) {
        float denominator = max((1.0 - normalization) * weights, length(vec2(real, imag)));
        return denominator > 1e-12 ? real / denominator : 0.0;
    }
    float norm = 3.0 * sqrt(bandwidth * bandwidth * bandwidth / (4.0 * sqrt(2.0) * anisotropy));
    return clamp(real / norm, -1.0, 1.0);
}

// Textured families: CPU scalar_noise_textured.inc, adapted from @Peace and @lumiey noise
// collection, Copyright (c) 2026, MIT (https://opensource.org/licenses/MIT).
vec3 sgnEvolutionBasis(vec3 p) {
    float xy = p.x + p.y;
    return vec3(p.xy + xy * -0.21132486540518711775 + p.z * 0.57735026918962576451,
                -xy * 0.57735026918962576451 + p.z * 0.57735026918962576451);
}

vec2 sgnEvolutionOrigin(vec3 p) {
    return p.xy + (p.x + p.y) * -0.21132486540518711775 - p.z * 0.57735026918962576451;
}

// Value, then the slope's evolution origin.
vec3 sgnGradientSample(vec3 p, uint seed) {
    vec3 q = sgnEvolutionBasis(p);
    vec3 f = q - floor(q);
    vec3 u = sgnFade3(f);
    vec3 du = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    ivec3 cell = sgnFloor(q);
    float value = 0.0;
    vec3 d = vec3(0.0);
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                vec3 offset = vec3(i, j, k);
                vec3 g = sgnGradient(cell + ivec3(i, j, k), seed);
                float n = dot(g, f - offset) / 1.5;
                vec3 w = mix(1.0 - u, u, offset);
                vec3 s = mix(-du, du, offset);
                value += n * w.x * w.y * w.z;
                d += g / 1.5 * w.x * w.y * w.z + n * vec3(s.x * w.y * w.z, w.x * s.y * w.z, w.x * w.y * s.z);
            }
        }
    }
    return vec3(value, sgnEvolutionOrigin(d));
}

float sgnScratchCell(vec2 local, ivec3 cell, uint salt, uint seed, float width, uint settings) {
    float waviness = sgnF(settings + 19u);
    float density = sgnF(settings + 20u);
    if (sgnUnit(cell, seed, salt ^ 0xa511e9b3u) >= density) {
        return 0.0;
    }
    float angle = 6.283185307179586 * sgnUnit(cell, seed, salt ^ 0x63d83595u);
    float c = cos(angle);
    float s = sin(angle);
    float shift = 2.0 * sgnUnit(cell, seed, salt ^ 0x8cb92ba7u) - 1.0;
    float phase = 6.283185307179586 * sgnUnit(cell, seed, salt ^ 0x3c6ef372u);
    float x = local.x * c - local.y * s + shift;
    float y = local.y * c + local.x * s + shift;
    float t = clamp(abs(x - cos(phase + y * 1.57) * waviness) / width, 0.0, 1.0);
    return (1.0 - t * t * (3.0 - 2.0 * t)) * clamp(y * 0.5 + 0.5, 0.0, 1.0);
}

float sgnWaveOctave(vec3 p, uint seed, uint settings) {
    vec3 q = sgnEvolutionBasis(p);
    vec3 f = q - floor(q);
    vec3 u = sgnFade3(f);
    ivec3 cell = sgnFloor(q);
    float waveFrequency = sgnF(settings + 22u);
    float frequencyVariation = sgnF(settings + 23u);
    float waveAngle = sgnF(settings + 24u);
    float angleVariation = sgnF(settings + 25u);
    float phase = sgnF(settings + 26u);
    phase -= roundEven(phase);
    float base = radians(waveAngle - 360.0 * roundEven(waveAngle / 360.0));
    float sum = 0.0;
    float squares = 0.0;
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                ivec3 corner = cell + ivec3(i, j, k);
                vec2 origin = sgnEvolutionOrigin(vec3(corner));
                float angle = base + (2.0 * sgnUnit(corner, seed, 0x5bd1e995u) - 1.0) * 3.141592653589793 * angleVariation;
                float frequency = waveFrequency * (1.0 - frequencyVariation * sgnUnit(corner, seed, 0x27d4eb2fu));
                float along = dot(p.xy - origin, vec2(cos(angle), sin(angle)));
                float weight = (i != 0 ? u.x : 1.0 - u.x) * (j != 0 ? u.y : 1.0 - u.y) * (k != 0 ? u.z : 1.0 - u.z);
                sum += weight * sin(6.283185307179586 * (frequency * along + sgnUnit(corner, seed, 0x165667b1u) + phase));
                squares += weight * weight;
            }
        }
    }
    return sum / sqrt(squares);
}

// Scratches (13), Paper (14), Stone (15) and Wave (16).
float sgnTextured(vec3 p, uint seed, uint settings, int family, int octaves, float roughness) {
    // The CPU cutoff is 1073741823/1024; its first excluded f32 value is 1048576.
    if (max(abs(p.x), max(abs(p.y), abs(p.z))) >= 1048576.0) {
        return 0.0;
    }
    float amplitude = 1.0;
    float factor = 1.0;
    float total = 0.0;
    float weight = 0.0;
    vec2 slope = vec2(0.0);
    for (int octave = 0; octave < octaves; ++octave) {
        if (family == 13) {
            vec2 q = p.xy * factor;
            float width = 2.0 * sgnF(settings + 18u);
            for (int layer = 0; layer < 8; ++layer) {
                uint salt = 0x2c1b3c6du * uint(layer + 1) ^ 0x297a2d39u * uint(octave + 1);
                vec2 local = fract(q) * 2.0 - 1.0;
                ivec2 cell = ivec2(sgnCell(q.x), sgnCell(q.y));
                float t = p.z * factor + 0.6180339887498949 * float(layer) + 0.3819660112501051 * float(octave);
                float blend = sin(1.5707963267948966 * fract(t));
                blend *= blend;
                int tz = sgnCell(t);
                float value = sgnScratchCell(local, ivec3(cell, tz), salt, seed, width, settings);
                value = max(blend * value, (1.0 - blend) * sgnScratchCell(local, ivec3(cell, tz - 1), salt, seed, width, settings));
                total = max(total, amplitude * value);
                q = vec2(q.x + 0.7 * q.y, -0.7 * q.x + q.y) - 12.31;
                width *= sqrt(1.49);
            }
        } else if (family == 14) {
            slope += amplitude * clamp(sgnGradientSample(p * factor, seed).yz * 0.5 + 0.5, 0.0, 1.0);
        } else if (family == 15) {
            slope += amplitude * sgnGradientSample(p * factor, seed).yz;
        } else {
            total += amplitude * sgnWaveOctave(p * factor, seed, settings);
        }
        weight += amplitude;
        amplitude *= family == 14 ? 0.6 + 0.4 * roughness : roughness;
        factor *= 2.0;
    }
    if (family == 13) {
        return 2.0 * total - 1.0;
    }
    if (family == 14) {
        return sqrt(2.0) * length(slope) / weight - 1.0;
    }
    if (family == 15) {
        p.xy += slope * sgnF(settings + 21u);
        total = 0.0;
        amplitude = 1.0;
        factor = 1.0;
        for (int octave = 0; octave < octaves; ++octave) {
            total += amplitude * sgnGradientSample(p * factor, seed).x;
            amplitude *= roughness;
            factor *= 2.0;
        }
    }
    return clamp(total / weight, -1.0, 1.0);
}

// The family signal before Contrast and Remap.
float sgnRawSignal(uint o, vec3 p, uint seed, float w) {
    float frequency = sgnF(o);
    int family = int(sgnF(o + 4u));
    int octaves = int(sgnF(o + 5u));
    float roughness = sgnF(o + 6u);
    bool useW = sgnF(o + 7u) != 0.0;
    uint settings = o + 16u;
    vec3 base = vec3(p.x * frequency - sgnF(o + 1u), p.y * frequency - sgnF(o + 2u), p.z * frequency);
    base.z += useW ? w : 0.0;
    if (family == 7) {
        return sgnCellular(base, seed, settings);
    }
    if (family >= 13) {
        return sgnTextured(base, seed, settings, family, octaves, roughness);
    }
    if (family >= 9) {
        return sgnExtended(base, seed, settings, family);
    }
    float amplitude = 1.0;
    float factor = 1.0;
    float total = 0.0;
    float weight = 0.0;
    for (int octave = 0; octave < octaves; ++octave) {
        vec3 q = base * factor;
        float v;
        if (family == 3 || family == 8) {
            v = sgnKernel(q, seed, settings, family == 8);
        } else if (family == 2) {
            v = sgnSimplex(q, seed);
        } else {
            v = sgnLattice(q, seed, family == 1);
        }
        if (family == 4) {
            v = abs(v);
        }
        if (family == 5) {
            v = 1.0 - abs(v);
        }
        total += v * amplitude;
        weight += amplitude;
        amplitude *= roughness;
        factor *= 2.0;
    }
    float value = weight > 0.0 ? total / weight : 0.0;
    if (family == 4 || family == 5) {
        value = 2.0 * value - 1.0;
    }
    return value;
}

// The bracketed cubic inversion of evaluate_spline_profile over `count` six-float knots.
float sgnSplineProfile(uint first, uint count, float position) {
    uint last = first + (count - 1u) * 6u;
    float x = clamp(position, 0.0, 1.0);
    if (x <= sgnF(first)) {
        return sgnF(first + 1u);
    }
    if (x >= sgnF(last)) {
        return sgnF(last + 1u);
    }
    uint end = first + 6u;
    while (end < last && sgnF(end) < x) {
        end += 6u;
    }
    uint start = end - 6u;
    float span = sgnF(end) - sgnF(start);
    x = (x - sgnF(start)) / span;
    float t = x;
    float outX = sgnF(start + 4u);
    float inX = sgnF(end + 2u);
    if (outX != span / 3.0 || inX != -span / 3.0) {
        float c = 3.0 * outX / span;
        float b = 3.0 * (1.0 + inX / span) - 2.0 * c;
        float a = 1.0 - b - c;
        float low = 0.0;
        float high = 1.0;
        for (int iteration = 0; iteration < 40; ++iteration) {
            float error = ((a * t + b) * t + c) * t - x;
            if (error == 0.0) {
                break;
            }
            if (error < 0.0) {
                low = t;
            } else {
                high = t;
            }
            float derivative = (3.0 * a * t + 2.0 * b) * t + c;
            float next = (low + high) * 0.5;
            if (iteration < 8 && derivative > 0.0) {
                float candidate = t - error / derivative;
                if (candidate > low && candidate < high) {
                    next = candidate;
                }
            }
            bool converged = abs(next - t) <= 1e-12;
            t = next;
            if (converged) {
                break;
            }
        }
    }
    float u = 1.0 - t;
    float a = sgnF(start + 1u);
    float d = sgnF(end + 1u);
    return u * u * u * a + 3.0 * u * u * t * (a + sgnF(start + 5u)) + 3.0 * u * t * t * (d + sgnF(end + 3u)) + t * t * t * d;
}

// One Procedural Noise sample in -1..1 at noise-domain point p (object units).
highp float sgnSample(highp uint row, highp vec4 p, highp float w, highp uint axis) {
    uint o = row * 4u;
    vec4 m = sgPool(row + 3u);
    vec3 q = vec3(m.x * p.x + m.z * p.y, m.y * p.x + m.w * p.y, p.z);
    uint seed = (uint(sgnF(o + 8u)) | (uint(sgnF(o + 9u)) << 16u)) + axis * 0x9e3779b9u;
    float value = clamp(sgnRawSignal(o, q, seed, w) * sgnF(o + 3u), -1.0, 1.0);
    uint count = uint(sgnF(o + 10u));
    if (count == 0u) {
        return value;
    }
    return clamp(sgnSplineProfile(o + 44u, count, (value + 1.0) * 0.5), -1.0, 1.0);
}
