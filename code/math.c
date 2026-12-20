// ---- RNG (xorshift32). The state is passed in, so every Sim has its own
// ---- independent, reproducible stream.
internal void
rng_seed(u32 *state, u32 seed) {
    // Spread small seeds (1, 2, 3 ...) so they don't give correlated streams.
    u32 x = (seed + 0x9E3779B9u) * 2654435761u;
    if (x == 0) x = 2463534242u;                 // xorshift must never hold 0
    *state = x;
    for (int i = 0; i < 4; i++) {                // warm up
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    }
    *state = x;
}

internal u32
random_u32(u32 *state) {
    u32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

// Uniform in [0, 1). Uses only 24 bits so the f32 conversion is exact and can
// never round up to 1.0f.
internal f32
random_num_generator(u32 *state) {
    return (f32)(random_u32(state) >> 8) * (1.0f / 16777216.0f);
}

internal f32
random_num_generator_in_range(u32 *state, f32 min, f32 max) {
    return min + random_num_generator(state) * (max - min);
}

// Uniform integer in [0, n).
internal int
random_int(u32 *state, int n) {
    if (n <= 0) return 0;
    return (int)(random_u32(state) % (u32)n);
}

internal f32
clamp(f32 min, f32 val, f32 max) {
    if (val > max) val = max;
    else if (val < min) val = min;
    return val;
}

internal int
clamp_int(int min, int val, int max) {
    if (val > max) val = max;
    else if (val < min) val = min;
    return val;
}

// Bright-ish colour so the snake never disappears into the dark arena.
internal u32
random_color(u32 *state) {
    u32 r = 64 + (u32)random_int(state, 192);
    u32 g = 64 + (u32)random_int(state, 192);
    u32 b = 64 + (u32)random_int(state, 192);
    return (r << 16) | (g << 8) | b;
}

internal v2 add_v2(v2 a, v2 b)            { return (v2){a.x + b.x, a.y + b.y}; }
internal v2 sub_v2(v2 a, v2 b)            { return (v2){a.x - b.x, a.y - b.y}; }
internal v2 scale_v2(v2 a, f32 s)         { return (v2){a.x * s, a.y * s}; }
internal v2 add_scalar_v2(v2 a, f32 p)    { return (v2){a.x + p, a.y + p}; }

// Component-wise clamp of v between lo and hi.
internal v2
clamp_v2(v2 v, v2 lo, v2 hi) {
    return (v2){clamp(lo.x, v.x, hi.x), clamp(lo.y, v.y, hi.y)};
}
