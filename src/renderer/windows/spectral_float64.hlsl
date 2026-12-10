// HLSL/DXIL do not provide double sqrt/floor/dot intrinsics. Never narrow
// optical calculations to float when translating the shared SPIR-V.
double spectral_dot(double2 a, double2 b) {
    precise double value = a.x * b.x + a.y * b.y;
    return value;
}
float spectral_dot(float2 a, float2 b) { return dot(a, b); }

double spectral_sqrt(double x) {
    uint low, high;
    asuint(x, low, high);
    if (x == 0.0L) return x;
    if (x < 0.0L) return asdouble(0u, 0x7ff80000u);
    if ((high & 0x7ff00000u) == 0x7ff00000u) return x;
    bool subnormal = (high & 0x7ff00000u) == 0u;
    if (subnormal) {
        x *= 18014398509481984.0L; // 2^54; normalize without losing bits.
        asuint(x, low, high);
    }
    // Exponent/mantissa seed, followed by a fixed budget of double Newton steps.
    precise double root = asdouble(0u, (high >> 1u) + 0x1ff80000u);
    [unroll] for (uint i = 0u; i < 6u; ++i) root = 0.5L * (root + x / root);
    return subnormal ? root * 7.450580596923828125e-9L : root; // 2^-27
}

double spectral_floor(double x) {
    uint low, high;
    asuint(x, low, high);
    int exponent = int((high >> 20u) & 0x7ffu) - 1023;
    if (exponent >= 52 || x == 0.0L) return x;
    bool negative = (high & 0x80000000u) != 0u;
    if (exponent < 0) return negative ? -1.0L : 0.0L;
    if (exponent < 20) {
        uint mask = 0x000fffffu >> uint(exponent);
        if (((high & mask) | low) == 0u) return x;
        high &= ~mask;
        low = 0u;
    } else {
        uint mask = 0xffffffffu >> uint(exponent - 20);
        if ((low & mask) == 0u) return x;
        low &= ~mask;
    }
    return asdouble(low, high) - (negative ? 1.0L : 0.0L);
}

double2 spectral_floor(double2 x) {
    return double2(spectral_floor(x.x), spectral_floor(x.y));
}
