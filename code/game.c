// game.c - the playable game: turns keyboard input into sim calls and draws
// the sim state. All game rules live in sim.c.

#define GAME_OVER_TIME 1.5f     // seconds the "GAME OVER" banner stays up

global Sim game_sim;
global b32 game_initialized = false;
global f32 game_over_timer = 0.f;

// ---- AI control ----------------------------------------------------------------------
// The agent decides once every game_agent.ticks simulation ticks (the rate it was trained at,
// stored in its file) from the SAME observation function the training used (sim_get_obs).
// The decision is just a queued turn, exactly like a key press.
#define AI_STUCK_LIMIT 300      // decisions without eating before the unstick burst (training used the same limit)
#define AI_BURST_LEN   8        // random decisions in an unstick burst

global Agent game_agent;        // all zero until a .snk file is loaded by the platform layer
global b32 ai_control = false;
global b32 ai_notice_missing = false;   // set when Tab is pressed but no agent is loaded; the platform layer explains why
global u32 ai_tick = 0;         // ticks since the last decision
global int ai_since_food = 0;   // decisions since the agent last ate
global int ai_last_food = 0;    // food_eaten at the previous decision
global int ai_burst_left = 0;   // remaining random decisions in the current unstick burst
global u32 ai_rng = 2463534242u;    // the game layer's own RNG, so the sim's random stream stays untouched

internal u32
ai_random(void) {
    ai_rng ^= ai_rng << 13;
    ai_rng ^= ai_rng >> 17;
    ai_rng ^= ai_rng << 5;
    return ai_rng;
}

internal void
ai_reset_counters(void) {
    ai_tick = 0;
    ai_since_food = 0;
    ai_last_food = game_sim.food_eaten;
    ai_burst_left = 0;
}

// Tab pressed. Without a loaded agent this does nothing (the HUD says NO AGENT).
internal void
ai_toggle(void) {
    if (!game_agent.loaded) { ai_notice_missing = true; return; }
    ai_control = !ai_control;
    if (ai_control) {
        // Play by the rules the agent learned in. Changing the wall mode mid-round would be
        // unfair, so start a fresh round when it differs.
        if ((u32)game_sim.walls_kill != game_agent.walls_kill) {
            sim_set_walls_kill(&game_sim, (int)game_agent.walls_kill);
            sim_new_round(&game_sim);
        }
        game_sim.dir_queue_count = 0;       // drop turns the human had queued
        ai_reset_counters();
    }
}

// Called once per tick while the AI is in control: every game_agent.ticks ticks, look at the
// game, let the network pick a direction, and queue it.
internal void
ai_update(void) {
    if (ai_tick == 0) {
        f32 obs[SIM_OBS_SIZE];
        sim_get_obs(&game_sim, obs);
        int action = agent_act(&game_agent, obs, 0);

        // A snake that circles forever never ends a round. After AI_STUCK_LIMIT decisions without
        // food, take a short burst of random turns to break out of the loop.
        if (game_sim.food_eaten != ai_last_food) {
            ai_last_food = game_sim.food_eaten;
            ai_since_food = 0;
        } else {
            ai_since_food++;
        }
        if (ai_burst_left == 0 && ai_since_food >= AI_STUCK_LIMIT) {
            ai_burst_left = AI_BURST_LEN;
            ai_since_food = 0;
        }
        if (ai_burst_left > 0) {
            action = (int)(ai_random() % SIM_NUM_ACTIONS);
            ai_burst_left--;
        }
        sim_queue_direction(&game_sim, action);
    }
    ai_tick = (ai_tick + 1) % game_agent.ticks;
}


internal void
game_update(Input *input) {
    if (!game_initialized) {
        u32 seed = (u32)time(0);
        sim_init(&game_sim, seed);
        ai_rng = (seed * 2654435761u) | 1u;
        game_initialized = true;
    }

    if (pressed(BUTTON_AI)) ai_toggle();

    // The sim never restarts itself; the game shows a banner and then starts a
    // new round (high score is kept).
    if (game_sim.game_over) {
        if (game_over_timer <= 0.f) game_over_timer = GAME_OVER_TIME;
        game_over_timer -= SIM_DT;
        if (game_over_timer <= 0.f) {
            game_over_timer = 0.f;
            sim_new_round(&game_sim);
            ai_reset_counters();
        }
        return;
    }

    if (ai_control) {
        ai_update();                        // the keyboard is ignored while the AI plays
    } else {
        if (pressed(BUTTON_UP))    sim_queue_direction(&game_sim, SIM_DIR_UP);
        if (pressed(BUTTON_DOWN))  sim_queue_direction(&game_sim, SIM_DIR_DOWN);
        if (pressed(BUTTON_LEFT))  sim_queue_direction(&game_sim, SIM_DIR_LEFT);
        if (pressed(BUTTON_RIGHT)) sim_queue_direction(&game_sim, SIM_DIR_RIGHT);
    }

    sim_tick(&game_sim);
}


internal void
draw_heart(v2 p, u32 color) {
    static const char *heart[] = {
        " ***    ***",
        "*****  *****",
        " **********",
        "  ********",
        "   ******",
        "    ****",
        "     **",
    };

    f32 block_half_size = .15f;
    p.x -= block_half_size * 11;
    f32 original_x = p.x;
    for (int i = 0; i < ArrayCount(heart); i++) {
        for (const char *at = heart[i]; *at; at++) {
            if (*at != ' ') {
                draw(p, (v2){block_half_size, block_half_size}, color, SHAPE_RECT);
            }
            p.x += block_half_size * 2.f;
        }
        p.y -= block_half_size * 2.f;
        p.x = original_x;
    }
}

internal void
render_game(void) {
    const Sim *s = &game_sim;

    clear_screen(0xE69F50);
    draw((v2){0.f, 0.f}, s->arena_half_size, 0x262D27, SHAPE_RECT);

    // lives
    v2 heart_p = (v2){-s->arena_half_size.x + 3.f, s->arena_half_size.y + 3.f};
    for (int i = 0; i < s->lives; i++) {
        draw_heart(heart_p, 0xEA2323);
        heart_p.x += 5.f;
    }

    // tail (oldest first so newer segments overlap older ones), then head, then food
    for (int i = s->tail_count - 1; i >= 0; i--) {
        draw(s->tail[i], s->head_half_size, s->head_color, SHAPE_CIRCLE);
    }
    draw(s->head_p, s->head_half_size, s->head_color, SHAPE_CIRCLE);
    draw(s->food_p, s->food_half_size, s->food_color, SHAPE_CIRCLE);

    // HUD
    u32 text_color = 0x4A1D54;
    u32 num_color = 0xFEF6EB;
    draw_words((v2){-s->arena_half_size.x + 4.f, s->arena_half_size.y + 6.f}, text_color, "LIVES");
    draw_words((v2){-8.f, s->arena_half_size.y + 6.f}, text_color, "HIGH SCORE");
    draw_score((v2){0.f, s->arena_half_size.y + 3.f}, num_color, (u32)s->high_score);
    draw_words((v2){26.f, s->arena_half_size.y + 6.f}, text_color, "SCORE");
    draw_score((v2){30.f, s->arena_half_size.y + 3.f}, num_color, (u32)s->score);

    // control mode, top right
    f32 hud_y = s->arena_half_size.y;
    draw_words((v2){60.f, hud_y + 6.f}, ai_control ? 0x167A3A : text_color, ai_control ? "AI" : "HUMAN");
    draw_words((v2){60.f, hud_y + 3.f}, text_color, game_agent.loaded ? "TAB SWITCH" : "NO AGENT");

    if (s->game_over) {
        draw_words((v2){-8.f, 0.f}, 0xFEF6EB, "GAME OVER");
    }
}
