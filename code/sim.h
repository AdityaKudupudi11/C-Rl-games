// sim.h - the Snake simulation core. No drawing, no windows, no globals.
//
// The same sim.c is compiled into the game exe (rendered by game.c) and into a
// shared library (snake_sim.dll / libsnake_sim.so) that Python drives.
#ifndef SIM_H
#define SIM_H

#if defined(SIM_DLL)
  #if defined(_WIN32)
    #define SIM_API __declspec(dllexport)
  #else
    #define SIM_API __attribute__((visibility("default")))
  #endif
#else
  #define SIM_API
#endif

// Bump when the exported API or the obs/info layout changes.
#define SIM_VERSION 1

// ---- timing: the sim only ever advances in fixed ticks ----
#define SIM_DT 0.016666668f           // 1/60 s

// ---- tuning ----
#define SIM_MAX_TAIL         1024
#define SIM_MAX_HISTORY      4096
#define SIM_REGION_ROWS      10
#define SIM_REGION_COLS      20
#define SIM_REGION_COUNT     (SIM_REGION_ROWS * SIM_REGION_COLS)
#define SIM_SEGMENT_DIST     1.5f     // distance along the path between tail segments
#define SIM_HISTORY_PREFILL  40       // path points laid out behind the head at spawn
#define SIM_START_TAIL       7
#define SIM_START_LIVES      3
#define SIM_SAFE_SEGMENTS    5        // the first N tail segments can never hit the head
#define SIM_BASE_SPEED       30.f
#define SIM_MAX_SPEED        90.f     // keeps movement per tick smaller than the head
#define SIM_FOOD_PULSE_SPEED 6.f      // world units / second
#define SIM_DIR_QUEUE_MAX    3

// Minimum distance the head must travel between two APPLIED turns. It has to be
// a little more than the head's full width (2 * half size = 3.0): otherwise two
// quick turns (UP then LEFT) steer the head straight back over its own tail row.
#ifndef SIM_MIN_TURN_DIST
#define SIM_MIN_TURN_DIST    3.5f
#endif
#define SIM_RAY_MAX          40.f     // distance that observation rays are normalised by

// 0 = leaving the arena wraps to the opposite side, 1 = touching a wall ends the round.
// Runtime-switchable with sim_set_walls_kill(); this is just the default.
#ifndef SIM_DEFAULT_WALLS_KILL
#define SIM_DEFAULT_WALLS_KILL 0
#endif

// ---- actions / directions (same order as the BUTTON_* enum) ----
enum { SIM_DIR_UP, SIM_DIR_DOWN, SIM_DIR_LEFT, SIM_DIR_RIGHT, SIM_NUM_ACTIONS };

// ---- event flags returned by sim_tick / sim_step ----
enum {
    SIM_EVENT_ATE  = 1,    // ate food
    SIM_EVENT_HIT  = 2,    // bit own tail, lost a life
    SIM_EVENT_DIED = 4,    // round is over (out of lives, or wall hit with walls_kill)
};

typedef struct {
    v2 min;
    v2 max;
    b32 occupied;
} Sim_Region;

typedef struct Sim {
    u32 rng;
    b32 walls_kill;
    b32 game_over;

    // arena
    v2 arena_half_size;
    f32 region_w, region_h;
    Sim_Region regions[SIM_REGION_COUNT];

    // head
    v2 head_p;
    int head_dir;               // SIM_DIR_*; velocity is ALWAYS dir * speed
    v2 head_last_rec;           // last point written into path_history
    v2 head_half_size;
    u32 head_color;
    f32 head_speed;

    // tail: segment i sits on the i-th most recent point of the path
    v2 tail[SIM_MAX_TAIL];
    int tail_count;
    v2 path_history[SIM_MAX_HISTORY];
    int history_count;

    // food
    v2 food_p;
    v2 food_half_size;
    v2 food_half_size_range;    // x = min, y = max
    f32 food_pulse_dir;         // +1 growing, -1 shrinking
    u32 food_color;
    int food_color_idx;

    // stats
    int lives, score, high_score, food_eaten;

    // pending turns (applied one per tick)
    int dir_queue[SIM_DIR_QUEUE_MAX];
    int dir_queue_count;
    f32 dist_since_turn;        // distance the head has moved since the last applied turn
} Sim;

// ---- observation / info layout ----
// Observation (SIM_OBS_SIZE floats, every value in about [-1, 1]):
//   0,1    food position relative to head / half the play field. With wrapping
//          walls this is the SHORTEST wrapped offset.
//   2..5   current heading one-hot            [up, down, left, right]
//   6,7    head position / play-field half size
//   8      tail length / 100 (clamped to 1)
//   9      lives / SIM_START_LIVES
//   10..13 distance to the nearest tail segment straight ahead in
//          [up, down, left, right]; 1.0 = nothing within SIM_RAY_MAX
//   14..17 distance to the wall in [up, down, left, right]; always 1.0 when walls wrap
#define SIM_OBS_SIZE 18

// Info (SIM_INFO_SIZE floats): score, lives, tail_count, food_eaten, speed,
//   head_x, head_y, food_x, food_y, game_over (0/1), high_score
#define SIM_INFO_SIZE 11

// ---- core API (usable directly from C) ----
SIM_API void sim_init(Sim *s, u32 seed);        // first-time setup of a Sim you own
SIM_API void sim_reset(Sim *s, u32 seed);       // full reset, keeps the walls_kill setting
SIM_API void sim_new_round(Sim *s);             // restart the round, keeps high score + rng stream
SIM_API void sim_set_walls_kill(Sim *s, int on);
SIM_API void sim_queue_direction(Sim *s, int dir);
SIM_API int  sim_tick(Sim *s);                  // advance one SIM_DT; returns SIM_EVENT_* flags

// ---- training-friendly API (what Python uses) ----
SIM_API Sim *sim_create(u32 seed);              // heap instance, free with sim_destroy
SIM_API void sim_destroy(Sim *s);
SIM_API int  sim_step(Sim *s, int action, int ticks);   // action: 0..3, or -1 for none
SIM_API int  sim_is_done(const Sim *s);
SIM_API void sim_get_obs(const Sim *s, float *out);     // SIM_OBS_SIZE floats
SIM_API void sim_get_info(const Sim *s, float *out);    // SIM_INFO_SIZE floats
SIM_API int  sim_get_tail(const Sim *s, float *out_xy, int max_segments);

// ---- constants, so Python never hard-codes them ----
SIM_API int   sim_version(void);
SIM_API int   sim_obs_size(void);
SIM_API int   sim_info_size(void);
SIM_API int   sim_num_actions(void);
SIM_API float sim_dt(void);

#endif // SIM_H
