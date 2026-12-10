// Flakes (SG_OP_FLAKES, docs/features/shader-graph.md 5.4): car-paint platelets as the cells
// of a jittered 3D Voronoi lattice. GLSL twin of include/vecto/core/shader_flakes.hpp (see
// there for the model); keep both in step. tools/shader_graph/generate_materials.py appends
// this file after shader_program.glsl (which declares sgFlakes), and particle_material.glsl
// includes it after shader_program.glsl. highp throughout: the hashes need full 32-bit
// integers and the cell position full float precision.
//
// Unlike the path tracer, this twin prefilters (5.4): platelets smaller than the pixel
// footprint (a.w) fade toward their mean, so the Filament viewport does not shimmer.

highp uint sgFlakesHash(highp uint v) {
    highp uint state = v * 747796405u + 2891336453u;
    highp uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

highp float sgFlakesUnit(highp uint h) {
    return float(h >> 8u) * (1.0 / 16777216.0);
}

highp uint sgFlakesCell(highp ivec3 cell, highp uint seed) {
    return sgFlakesHash(uint(cell.x) ^ sgFlakesHash(uint(cell.y) ^ sgFlakesHash(uint(cell.z) ^ seed)));
}

// Stream 0 is presence, 1 and 2 the tilt, 3 Random.
highp float sgFlakesStream(highp uint cell, highp uint index) {
    return sgFlakesUnit(sgFlakesHash(cell + (index + 1u) * 0x9e3779b9u));
}

highp float sgFlakesEdge(highp float edge, highp float distance) {
    highp float t = clamp(distance / edge, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

highp vec3 sgFlakesTilt(highp uint cell, highp float cosSpread) {
    highp float cosTheta = 1.0 - sgFlakesStream(cell, 1u) * (1.0 - cosSpread);
    highp float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    highp float phi = 6.28318530718 * sgFlakesStream(cell, 2u);
    return vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
}

// a.xyz the point, a.w the footprint; b = (Size, Coverage, Spread degrees); pool row `row` =
// (Layers, Seed). Returns (tilt x, tilt y, Mask, Random).
highp vec4 sgFlakes(highp vec4 a, highp vec4 b, highp uint row) {
    highp vec4 settings = sgPool(row);
    highp float coverage = clamp(b.y, 0.0, 1.0);
    highp float cosSpread = cos(clamp(b.z, 0.0, 90.0) * 0.0174532925199);
    int layers = int(clamp(floor(settings.x + 0.5), 1.0, 3.0));
    highp uint seed = uint(floor(clamp(settings.y, 0.0, 4.0e9) + 0.5));
    highp float presence = coverage >= 1.0 ? 1.0 : 1.0 - pow(1.0 - coverage, 1.0 / float(layers));
    highp float cellSize = max(b.x, 1.0e-6);
    highp float relative = a.w > 0.0 ? a.w / cellSize : 0.0;
    highp float edge = max(relative * 0.75, 0.05);
    highp float fade = sgFlakesEdge(1.0, (relative - 0.3) / 0.7);
    highp float open = 1.0;
    highp vec3 sum = vec3(0.0);
    highp float best = -1.0;
    highp float random = 0.0;
    for (int layer = 0; layer < 3; ++layer) {
        if (layer >= layers) {
            break;
        }
        highp uint layerSeed = sgFlakesHash(seed ^ (uint(layer + 1) * 0x68bc21ebu));
        highp float offset = 0.37 * float(layer);
        highp vec3 q = a.xyz / cellSize + vec3(offset, offset * 1.618, offset * 2.414);
        highp vec3 base = floor(q);
        highp vec3 f = q - base;
        highp ivec3 cell = ivec3(base);
        highp float d1 = 1.0e30;
        highp float d2 = 1.0e30;
        highp vec3 r1 = vec3(0.0);
        highp vec3 r2 = vec3(0.0);
        highp uint h1 = 0u;
        highp uint h2 = 0u;
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    highp uint h = sgFlakesCell(cell + ivec3(dx, dy, dz), layerSeed);
                    highp uint j = sgFlakesHash(h);
                    highp vec3 jitter = (vec3(float(j & 1023u), float((j >> 10u) & 1023u),
                                              float((j >> 20u) & 1023u)) + 0.5) * (1.0 / 1024.0);
                    highp vec3 r = vec3(float(dx), float(dy), float(dz)) + 0.5 + (jitter - 0.5) * 0.9 - f;
                    highp float d = dot(r, r);
                    if (d < d1) {
                        d2 = d1;
                        r2 = r1;
                        h2 = h1;
                        d1 = d;
                        r1 = r;
                        h1 = h;
                    } else if (d < d2) {
                        d2 = d;
                        r2 = r;
                        h2 = h;
                    }
                }
            }
        }
        highp vec3 u = r2 - r1;
        highp float span = length(u);
        highp float border = span > 0.0 ? dot(r1 + r2, u) * 0.5 / span : 0.0;
        highp float inside = 0.5 + 0.5 * sgFlakesEdge(edge, border);
        highp float w1 = sgFlakesStream(h1, 0u) < presence ? inside : 0.0;
        highp float w2 = sgFlakesStream(h2, 0u) < presence ? 1.0 - inside : 0.0;
        highp float mask = w1 + w2;
        highp vec3 v = w1 * sgFlakesTilt(h1, cosSpread) + w2 * sgFlakesTilt(h2, cosSpread);
        mask += (presence - mask) * fade;
        v = vec3(v.xy * (1.0 - fade), v.z + (presence - v.z) * fade);
        highp float front = open * max(w1, w2);
        if (front > best) {
            best = front;
            random = sgFlakesStream(w1 >= w2 ? h1 : h2, 3u);
        }
        sum += open * v;
        open *= 1.0 - mask;
    }
    sum.z += open;
    highp float total = length(sum);
    highp vec2 tilt = total > 0.0 ? sum.xy / total : vec2(0.0);
    return vec4(tilt, 1.0 - open, random);
}
