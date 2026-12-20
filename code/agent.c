// agent.c - a tiny neural-network agent in plain C.
//
// Loads a .snk file (see training/agent_file.py for the format) and runs the forward pass
// of a fully connected network with ReLU hidden layers. No external libraries.
// Needs utils.c and sim.h (for the observation size / action count) included before it.
//
// To use a different agent: train it, convert it to a .snk file, give the game that file.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define AGENT_FORMAT_VERSION 1
#define AGENT_MAX_LAYERS     8
#define AGENT_MAX_DIM        1024

enum { AGENT_OK = 0, AGENT_ERR_NOFILE = 1, AGENT_ERR_BAD = 2 };

typedef struct {
    b32 loaded;
    u32 obs_dim, n_actions;
    u32 ticks;                  // simulation ticks per decision, as the agent was trained
    u32 walls_kill;             // wall mode the agent was trained in (0 wrap, 1 kill)
    u32 n_layers;
    int in_dim[AGENT_MAX_LAYERS], out_dim[AGENT_MAX_LAYERS];
    f32 *W[AGENT_MAX_LAYERS];   // W[l][o * in_dim + i]
    f32 *b[AGENT_MAX_LAYERS];
    f32 *data;                  // one block holding every weight and bias
    f32 *buf_a, *buf_b;         // scratch space for activations
    char name[260];
} Agent;


internal void
agent_free(Agent *a) {
    free(a->data);
    free(a->buf_a);
    free(a->buf_b);
    memset(a, 0, sizeof(*a));
}

// Returns AGENT_OK, AGENT_ERR_NOFILE (file missing) or AGENT_ERR_BAD (file present but unusable).
// On failure the Agent is left empty (loaded = false) and err holds a readable message.
internal int
agent_load(Agent *a, const char *path, char *err, int err_size) {
#define AGENT_FAIL(code, ...)                               \
    do {                                                    \
        snprintf(err, (size_t)err_size, __VA_ARGS__);       \
        if (f) { fclose(f); }                               \
        agent_free(a);                                      \
        return (code);                                      \
    } while (0)
    FILE *f = 0;
    agent_free(a);
    err[0] = 0;

    f = fopen(path, "rb");
    if (!f) AGENT_FAIL(AGENT_ERR_NOFILE, "Cannot open agent file:\n%s", path);

    char magic[4];
    u32 h[7];     // format_version, sim_version, obs_dim, n_actions, ticks, walls_kill, n_layers
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "SNKA", 4) != 0)
        AGENT_FAIL(AGENT_ERR_BAD, "%s\nis not a snake agent file (bad header).", path);
    if (fread(h, 4, 7, f) != 7)
        AGENT_FAIL(AGENT_ERR_BAD, "%s\nis truncated (header).", path);

    if (h[0] != AGENT_FORMAT_VERSION)
        AGENT_FAIL(AGENT_ERR_BAD, "Agent file format version %u is not supported (this game reads version %d).", h[0], AGENT_FORMAT_VERSION);
    if (h[1] != (u32)SIM_VERSION)
        AGENT_FAIL(AGENT_ERR_BAD, "This agent was made for simulation version %u, but the game is version %d.\nRetrain it or export it again.", h[1], SIM_VERSION);
    if (h[2] != (u32)SIM_OBS_SIZE)
        AGENT_FAIL(AGENT_ERR_BAD, "This agent expects %u observation values, but the game provides %d.", h[2], SIM_OBS_SIZE);
    if (h[3] != (u32)SIM_NUM_ACTIONS)
        AGENT_FAIL(AGENT_ERR_BAD, "This agent has %u actions, but the game has %d.", h[3], SIM_NUM_ACTIONS);
    if (h[4] < 1 || h[4] > 60)
        AGENT_FAIL(AGENT_ERR_BAD, "Invalid ticks-per-decision in agent file: %u.", h[4]);
    if (h[5] > 1)
        AGENT_FAIL(AGENT_ERR_BAD, "Invalid wall mode in agent file: %u.", h[5]);
    if (h[6] < 1 || h[6] > AGENT_MAX_LAYERS)
        AGENT_FAIL(AGENT_ERR_BAD, "Invalid layer count in agent file: %u (max %d).", h[6], AGENT_MAX_LAYERS);

    a->obs_dim = h[2]; a->n_actions = h[3]; a->ticks = h[4]; a->walls_kill = h[5]; a->n_layers = h[6];

    size_t total = 0;
    int max_dim = (int)a->obs_dim;
    for (u32 l = 0; l < a->n_layers; l++) {
        u32 d[2];
        if (fread(d, 4, 2, f) != 2) AGENT_FAIL(AGENT_ERR_BAD, "%s\nis truncated (layer table).", path);
        if (d[0] < 1 || d[0] > AGENT_MAX_DIM || d[1] < 1 || d[1] > AGENT_MAX_DIM)
            AGENT_FAIL(AGENT_ERR_BAD, "Layer %u has an invalid size (%u x %u).", l, d[0], d[1]);
        u32 expected_in = l == 0 ? a->obs_dim : (u32)a->out_dim[l - 1];
        if (d[0] != expected_in)
            AGENT_FAIL(AGENT_ERR_BAD, "Layer %u expects %u inputs but the previous layer outputs %u.", l, d[0], expected_in);
        a->in_dim[l] = (int)d[0];
        a->out_dim[l] = (int)d[1];
        if ((int)d[1] > max_dim) max_dim = (int)d[1];
        total += (size_t)d[0] * d[1] + d[1];
    }
    if ((u32)a->out_dim[a->n_layers - 1] != a->n_actions)
        AGENT_FAIL(AGENT_ERR_BAD, "The last layer has %d outputs but the agent has %u actions.", a->out_dim[a->n_layers - 1], a->n_actions);

    a->data  = (f32 *)malloc(total * sizeof(f32));
    a->buf_a = (f32 *)malloc((size_t)max_dim * sizeof(f32));
    a->buf_b = (f32 *)malloc((size_t)max_dim * sizeof(f32));
    if (!a->data || !a->buf_a || !a->buf_b) AGENT_FAIL(AGENT_ERR_BAD, "Out of memory loading the agent.");

    if (fread(a->data, sizeof(f32), total, f) != total)
        AGENT_FAIL(AGENT_ERR_BAD, "%s\nis truncated (weights).", path);
    if (fgetc(f) != EOF)
        AGENT_FAIL(AGENT_ERR_BAD, "%s\nhas unexpected extra data after the weights.", path);
    for (size_t k = 0; k < total; k++) {
        if (!isfinite(a->data[k])) AGENT_FAIL(AGENT_ERR_BAD, "%s\ncontains an invalid number (NaN or infinity).", path);
    }

    f32 *p = a->data;
    for (u32 l = 0; l < a->n_layers; l++) {
        a->W[l] = p; p += (size_t)a->in_dim[l] * a->out_dim[l];
        a->b[l] = p; p += a->out_dim[l];
    }

    // keep just the file name for display
    const char *base = path;
    for (const char *c = path; *c; c++) if (*c == '\\' || *c == '/') base = c + 1;
    snprintf(a->name, sizeof(a->name), "%s", base);

    fclose(f);
    a->loaded = true;
    return AGENT_OK;
#undef AGENT_FAIL
}

// Forward pass. obs must hold obs_dim floats. Returns the action with the highest Q-value
// (the lowest index on a tie, like numpy.argmax). q_out may be 0, or room for n_actions floats.
internal int
agent_act(const Agent *a, const f32 *obs, f32 *q_out) {
    const f32 *x = obs;
    f32 *y = a->buf_a;
    for (u32 l = 0; l < a->n_layers; l++) {
        int in = a->in_dim[l], out = a->out_dim[l];
        b32 relu = (l + 1 < a->n_layers);
        for (int o = 0; o < out; o++) {
            const f32 *w = a->W[l] + (size_t)o * in;
            f32 sum = a->b[l][o];
            for (int i = 0; i < in; i++) sum += w[i] * x[i];
            if (relu && sum < 0.f) sum = 0.f;
            y[o] = sum;
        }
        x = y;
        y = (y == a->buf_a) ? a->buf_b : a->buf_a;      // ping-pong between the two scratch buffers
    }
    int best = 0;
    for (u32 k = 1; k < a->n_actions; k++) if (x[k] > x[best]) best = (int)k;
    if (q_out) for (u32 k = 0; k < a->n_actions; k++) q_out[k] = x[k];
    return best;
}
