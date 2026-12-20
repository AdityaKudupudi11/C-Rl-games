// sim.c - Snake simulation core. See sim.h for the API and data layout.
// Needs utils.c, math.c and collision.c included before it.
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sim.h"

global const v2 sim_dir_vec[SIM_NUM_ACTIONS] = {
    {0.f, 1.f},     // SIM_DIR_UP
    {0.f, -1.f},    // SIM_DIR_DOWN
    {-1.f, 0.f},    // SIM_DIR_LEFT
    {1.f, 0.f},     // SIM_DIR_RIGHT
};

global const u32 sim_food_colors[2] = {0x45FFB7, 0xD445FF};


// ------------------------------------------------------------ helpers

internal void
push_history(Sim *s, v2 p) {
    s->path_history[s->history_count % SIM_MAX_HISTORY] = p;
    s->history_count++;
}

// Tail segment i sits on the i-th most recent path point.
internal void
update_tail(Sim *s) {
    for (int i = 0; i < s->tail_count; i++) {
        int idx = s->history_count - (i + 1);
        if (idx >= 0) s->tail[i] = s->path_history[idx % SIM_MAX_HISTORY];
    }
}

internal int
get_region_index(const Sim *s, v2 p) {
    f32 margin_x = s->arena_half_size.x - s->food_half_size_range.y;
    f32 margin_y = s->arena_half_size.y - s->food_half_size_range.y;

    int col = (int)floorf((p.x + margin_x) / s->region_w);
    int row = (int)floorf((p.y + margin_y) / s->region_h);

    col = clamp_int(0, col, SIM_REGION_COLS - 1);
    row = clamp_int(0, row, SIM_REGION_ROWS - 1);
    return row * SIM_REGION_COLS + col;
}

internal void
update_regions(Sim *s) {
    for (int i = 0; i < SIM_REGION_COUNT; i++) s->regions[i].occupied = false;

    for (int i = 0; i < s->tail_count; i++) {
        s->regions[get_region_index(s, s->tail[i])].occupied = true;
    }
    s->regions[get_region_index(s, s->head_p)].occupied = true;
}

internal void
food_spawn(Sim *s) {
    update_regions(s);

    // Choose uniformly among FREE regions (never loops forever, can pick any region).
    int free_ids[SIM_REGION_COUNT];
    int free_count = 0;
    for (int i = 0; i < SIM_REGION_COUNT; i++) {
        if (!s->regions[i].occupied) free_ids[free_count++] = i;
    }
    int id = free_count ? free_ids[random_int(&s->rng, free_count)]
                        : random_int(&s->rng, SIM_REGION_COUNT);

    s->food_p.x = random_num_generator_in_range(&s->rng, s->regions[id].min.x, s->regions[id].max.x);
    s->food_p.y = random_num_generator_in_range(&s->rng, s->regions[id].min.y, s->regions[id].max.y);
}


// ------------------------------------------------------------ setup

// Starts a fresh round. Keeps high_score, walls_kill and the RNG stream.
SIM_API void
sim_new_round(Sim *s) {
    s->game_over = false;

    s->head_p = (v2){-20.f, 0.f};
    s->head_dir = SIM_DIR_RIGHT;
    s->head_last_rec = s->head_p;
    s->head_speed = SIM_BASE_SPEED;
    s->head_color = 0x50E66A;

    s->tail_count = SIM_START_TAIL;
    s->lives = SIM_START_LIVES;
    s->score = 0;
    s->food_eaten = 0;
    s->dir_queue_count = 0;
    s->dist_since_turn = SIM_MIN_TURN_DIST;     // the first turn of a round is never delayed

    // Lay a straight trail behind the head so the whole tail exists from tick 0.
    s->history_count = 0;
    for (int k = SIM_HISTORY_PREFILL; k >= 1; k--) {
        push_history(s, (v2){s->head_p.x - k * SIM_SEGMENT_DIST, s->head_p.y});
    }
    update_tail(s);

    s->food_half_size = (v2){s->food_half_size_range.y, s->food_half_size_range.y};
    s->food_pulse_dir = -1.f;
    s->food_color_idx = 0;
    s->food_color = sim_food_colors[0];
    food_spawn(s);
}

// Full reset with a new seed. The walls_kill setting survives, high score does not.
SIM_API void
sim_reset(Sim *s, u32 seed) {
    b32 walls_kill = s->walls_kill;
    memset(s, 0, sizeof(*s));
    s->walls_kill = walls_kill;
    rng_seed(&s->rng, seed);

    s->head_half_size = (v2){1.5f, 1.5f};
    s->food_half_size_range = (v2){0.75f, 2.5f};
    s->arena_half_size = (v2){85.f, 40.f};

    s->region_w = ((s->arena_half_size.x - s->food_half_size_range.y) * 2) / SIM_REGION_COLS;
    s->region_h = ((s->arena_half_size.y - s->food_half_size_range.y) * 2) / SIM_REGION_ROWS;

    int idx = 0;
    for (int r = 0; r < SIM_REGION_ROWS; r++) {
        for (int c = 0; c < SIM_REGION_COLS; c++) {
            s->regions[idx].min = (v2){-(s->arena_half_size.x - s->food_half_size_range.y) + c * s->region_w,
                                       -(s->arena_half_size.y - s->food_half_size_range.y) + r * s->region_h};
            s->regions[idx].max = (v2){s->regions[idx].min.x + s->region_w,
                                       s->regions[idx].min.y + s->region_h};
            idx++;
        }
    }

    sim_new_round(s);
}

SIM_API void
sim_init(Sim *s, u32 seed) {
    memset(s, 0, sizeof(*s));
    s->walls_kill = SIM_DEFAULT_WALLS_KILL;
    sim_reset(s, seed);
}

SIM_API void
sim_set_walls_kill(Sim *s, int on) {
    s->walls_kill = on ? true : false;
}


// ------------------------------------------------------------ input

// Queue a turn, validated against the heading it will follow (the last queued
// turn, or the current heading). Only 90-degree turns are accepted, so the
// snake can never reverse into itself no matter how fast turns are requested.
// UP/DOWN share an axis (ids 0,1) and LEFT/RIGHT share one (ids 2,3).
SIM_API void
sim_queue_direction(Sim *s, int dir) {
    if (dir < 0 || dir >= SIM_NUM_ACTIONS) return;
    if (s->dir_queue_count >= SIM_DIR_QUEUE_MAX) return;
    int ref = s->dir_queue_count ? s->dir_queue[s->dir_queue_count - 1] : s->head_dir;
    if ((ref >> 1) != (dir >> 1)) s->dir_queue[s->dir_queue_count++] = dir;
}


// ------------------------------------------------------------ simulation

SIM_API int
sim_tick(Sim *s) {
    if (s->game_over) return 0;
    int events = 0;
    const f32 dt = SIM_DT;

    // --- turning: apply ONE queued turn, but only once the head has travelled
    //     SIM_MIN_TURN_DIST since the previous applied turn. Until then the turn
    //     stays queued. This is what stops UP-then-LEFT mashing from reversing
    //     the snake onto its own tail. ---
    if (s->dir_queue_count > 0 && s->dist_since_turn >= SIM_MIN_TURN_DIST) {
        s->head_dir = s->dir_queue[0];
        for (int i = 1; i < s->dir_queue_count; i++) s->dir_queue[i - 1] = s->dir_queue[i];
        s->dir_queue_count--;
        s->dist_since_turn = 0.f;
    }

    // --- move head (velocity is always dir * speed, so speed-ups apply at once) ---
    v2 dir = sim_dir_vec[s->head_dir];
    s->head_p.x += dir.x * s->head_speed * dt;
    s->head_p.y += dir.y * s->head_speed * dt;
    s->dist_since_turn += s->head_speed * dt;

    // --- arena walls (the head stays fully inside the play area) ---
    f32 lim_x = s->arena_half_size.x - s->head_half_size.x;
    f32 lim_y = s->arena_half_size.y - s->head_half_size.y;
    if (s->walls_kill) {
        if (s->head_p.x > lim_x || s->head_p.x < -lim_x || s->head_p.y > lim_y || s->head_p.y < -lim_y) {
            s->game_over = true;
            return SIM_EVENT_DIED;
        }
    } else {
        b32 wrapped = false;
        if (s->head_p.x > lim_x)       { s->head_p.x -= 2.f * lim_x; wrapped = true; }
        else if (s->head_p.x < -lim_x) { s->head_p.x += 2.f * lim_x; wrapped = true; }
        if (s->head_p.y > lim_y)       { s->head_p.y -= 2.f * lim_y; wrapped = true; }
        else if (s->head_p.y < -lim_y) { s->head_p.y += 2.f * lim_y; wrapped = true; }
        if (wrapped) s->head_last_rec = s->head_p;   // don't interpolate across the arena
    }

    // --- record the path at exact SIM_SEGMENT_DIST intervals, so tail spacing
    //     does not depend on speed or frame rate. The guard caps the number of
    //     points per tick (normally 0 or 1) as a safety net. ---
    for (int guard = 0; guard < 16; guard++) {
        f32 dx = s->head_p.x - s->head_last_rec.x;
        f32 dy = s->head_p.y - s->head_last_rec.y;
        f32 d2 = dx * dx + dy * dy;
        if (d2 < SIM_SEGMENT_DIST * SIM_SEGMENT_DIST) break;
        f32 d = sqrtf(d2);
        s->head_last_rec.x += dx / d * SIM_SEGMENT_DIST;
        s->head_last_rec.y += dy / d * SIM_SEGMENT_DIST;
        push_history(s, s->head_last_rec);
    }
    update_tail(s);

    // --- self collision: cut the tail at the hit segment, lose a life ---
    for (int i = SIM_SAFE_SEGMENTS; i < s->tail_count; i++) {
        if (is_colliding(s->head_p, s->tail[i], s->head_half_size, s->head_half_size)) {
            s->tail_count = i;
            s->head_color = random_color(&s->rng);
            s->lives--;
            events |= SIM_EVENT_HIT;
            if (s->lives <= 0) {
                s->lives = 0;
                s->game_over = true;
                return events | SIM_EVENT_DIED;
            }
            break;
        }
    }

    // --- food pulse (time based, flips colour at each extreme) ---
    f32 size = s->food_half_size.x + s->food_pulse_dir * SIM_FOOD_PULSE_SPEED * dt;
    if (size >= s->food_half_size_range.y) {
        size = s->food_half_size_range.y;
        s->food_pulse_dir = -1.f;
        s->food_color_idx = (s->food_color_idx + 1) % 2;
        s->food_color = sim_food_colors[s->food_color_idx];
    } else if (size <= s->food_half_size_range.x) {
        size = s->food_half_size_range.x;
        s->food_pulse_dir = 1.f;
        s->food_color_idx = (s->food_color_idx + 1) % 2;
        s->food_color = sim_food_colors[s->food_color_idx];
    }
    s->food_half_size = (v2){size, size};

    // --- eating ---
    if (is_colliding(s->head_p, s->food_p, s->head_half_size, s->food_half_size)) {
        s->food_eaten++;
        s->score += s->tail_count;
        if (s->score > s->high_score) s->high_score = s->score;
        s->head_speed = clamp(SIM_BASE_SPEED, s->head_speed + s->tail_count / 50.f, SIM_MAX_SPEED);

        if (s->tail_count < SIM_MAX_TAIL) {
            s->tail[s->tail_count] = s->tail_count > 0 ? s->tail[s->tail_count - 1] : s->head_p;
            s->tail_count++;
        }
        food_spawn(s);
        events |= SIM_EVENT_ATE;
    }

    return events;
}


// ------------------------------------------------------------ training API

SIM_API Sim *
sim_create(u32 seed) {
    Sim *s = (Sim *)calloc(1, sizeof(Sim));
    if (!s) return 0;
    sim_init(s, seed);
    return s;
}

SIM_API void
sim_destroy(Sim *s) {
    free(s);
}

// Queue `action` (0..3, or -1 for none) and advance `ticks` fixed ticks.
// Stops early when the round ends. Returns the OR of all SIM_EVENT_* flags.
SIM_API int
sim_step(Sim *s, int action, int ticks) {
    if (action >= 0) sim_queue_direction(s, action);
    int events = 0;
    for (int t = 0; t < ticks; t++) {
        events |= sim_tick(s);
        if (s->game_over) break;
    }
    return events;
}

SIM_API int
sim_is_done(const Sim *s) {
    return s->game_over ? 1 : 0;
}

// Distance (normalised) along `dir` to the nearest tail segment in that lane.
internal f32
tail_ray(const Sim *s, int dir) {
    v2 d = sim_dir_vec[dir];
    f32 lane = s->head_half_size.x * 2.f;       // segments closer than this to the ray hit the head
    f32 best = SIM_RAY_MAX;
    for (int i = SIM_SAFE_SEGMENTS; i < s->tail_count; i++) {
        f32 rx = s->tail[i].x - s->head_p.x;
        f32 ry = s->tail[i].y - s->head_p.y;
        f32 along = rx * d.x + ry * d.y;
        f32 perp = fabsf(rx * d.y - ry * d.x);
        if (along > 0.f && perp < lane && along < best) best = along;
    }
    return best / SIM_RAY_MAX;
}

SIM_API void
sim_get_obs(const Sim *s, float *out) {
    f32 lim_x = s->arena_half_size.x - s->head_half_size.x;
    f32 lim_y = s->arena_half_size.y - s->head_half_size.y;

    // food offset (shortest wrapped offset when the walls wrap)
    f32 dx = s->food_p.x - s->head_p.x;
    f32 dy = s->food_p.y - s->head_p.y;
    f32 nx, ny;
    if (s->walls_kill) {
        nx = dx / (2.f * lim_x);
        ny = dy / (2.f * lim_y);
    } else {
        f32 px = 2.f * lim_x, py = 2.f * lim_y;
        dx -= px * roundf(dx / px);
        dy -= py * roundf(dy / py);
        nx = dx / (0.5f * px);
        ny = dy / (0.5f * py);
    }
    out[0] = clamp(-1.f, nx, 1.f);
    out[1] = clamp(-1.f, ny, 1.f);

    for (int i = 0; i < SIM_NUM_ACTIONS; i++) out[2 + i] = (s->head_dir == i) ? 1.f : 0.f;

    out[6] = clamp(-1.f, s->head_p.x / lim_x, 1.f);
    out[7] = clamp(-1.f, s->head_p.y / lim_y, 1.f);
    out[8] = clamp(0.f, s->tail_count / 100.f, 1.f);
    out[9] = (f32)s->lives / (f32)SIM_START_LIVES;

    for (int i = 0; i < SIM_NUM_ACTIONS; i++) out[10 + i] = tail_ray(s, i);

    if (s->walls_kill) {
        out[14] = clamp(0.f, (lim_y - s->head_p.y) / SIM_RAY_MAX, 1.f);   // up
        out[15] = clamp(0.f, (s->head_p.y + lim_y) / SIM_RAY_MAX, 1.f);   // down
        out[16] = clamp(0.f, (s->head_p.x + lim_x) / SIM_RAY_MAX, 1.f);   // left
        out[17] = clamp(0.f, (lim_x - s->head_p.x) / SIM_RAY_MAX, 1.f);   // right
    } else {
        out[14] = out[15] = out[16] = out[17] = 1.f;
    }
}

SIM_API void
sim_get_info(const Sim *s, float *out) {
    out[0] = (f32)s->score;
    out[1] = (f32)s->lives;
    out[2] = (f32)s->tail_count;
    out[3] = (f32)s->food_eaten;
    out[4] = s->head_speed;
    out[5] = s->head_p.x;
    out[6] = s->head_p.y;
    out[7] = s->food_p.x;
    out[8] = s->food_p.y;
    out[9] = s->game_over ? 1.f : 0.f;
    out[10] = (f32)s->high_score;
}

// Copies up to max_segments tail positions as x,y pairs. Returns how many.
SIM_API int
sim_get_tail(const Sim *s, float *out_xy, int max_segments) {
    int n = s->tail_count < max_segments ? s->tail_count : max_segments;
    for (int i = 0; i < n; i++) {
        out_xy[2 * i]     = s->tail[i].x;
        out_xy[2 * i + 1] = s->tail[i].y;
    }
    return n;
}

SIM_API int   sim_version(void)     { return SIM_VERSION; }
SIM_API int   sim_obs_size(void)    { return SIM_OBS_SIZE; }
SIM_API int   sim_info_size(void)   { return SIM_INFO_SIZE; }
SIM_API int   sim_num_actions(void) { return SIM_NUM_ACTIONS; }
SIM_API float sim_dt(void)          { return SIM_DT; }
