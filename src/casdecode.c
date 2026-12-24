/*
 * casdecode.c - streaming decoder for ABC80 cassette audio
 *
 * Signal chain:
 *
 *   samples -> low-pass -> Schmitt trigger with a small envelope-relative
 *   hysteresis -> edge times (sub-sample, at the zero crossing) ->
 *   intervals -> FM decode with a tracking cell length -> sync hunt ->
 *   259-byte block body -> ETX/checksum check.
 *
 * Lessons from real tapes, which the constants below encode:
 *
 *  - The mid-cell edge of a "1" is often far off-centre (0.7/0.35 cell
 *    splits are common), so single intervals cannot be classified against a
 *    fixed long/short threshold.  See fm_step().
 *  - Some short half-cells barely leave zero, so the hysteresis band must
 *    be small; a missed edge pair slips a bit and ruins the rest of the
 *    block.
 *  - No DC blocker: its droop skews the timing of edges after long halves.
 *  - The cell-length tracker must be clamped well inside 2:1 of nominal, or
 *    noise before a leadin can walk it to where two 0 cells look like one
 *    1 cell, and it then locks onto that misreading.
 *  - Do not try to "repair" failed blocks by flipping uncertain decisions
 *    until the checksum matches.  The checksum is a plain byte sum, which
 *    such alternative decodes can satisfy by accident; an experiment on a
 *    real tape produced a wrong block that passed.
 */
#include "casdecode.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NOMINAL_BAUD 730.0
#define GAP_CELLS 3.0     /* an interval this long is silence or a dropout */
#define TRACK_RATE (1.0 / 16)
#define HYSTERESIS 0.08   /* Schmitt band, relative to the peak envelope */
#define CELL_MIN 0.80     /* allowed tape speed range, relative to nominal */
#define CELL_MAX 1.25
#define SILENCE 1e-4      /* envelope below this: no signal at all */
#define BODY_BITS (CASDEC_BODY_LEN * 8)

/*
 * FM bit decisions.  Each bit cell is one interval (0) or two (1).  With
 * one interval of lookahead, pick whichever grouping lands closer to a
 * whole cell: the pending interval alone, or it plus the next one.
 */
struct fm
{
    double L0;    /* nominal cell length (samples) */
    double L;     /* tracked cell length */
    bool pending; /* an interval is waiting for its decision */
    double p;     /* ...its length */
};

/* Feed one interval.  Returns -1 if no bit is complete yet, else the bit. */
static int fm_step(struct fm* f, double dt)
{
    if (!f->pending) {
        f->pending = true;
        f->p = dt;
        return -1;
    }

    double e0 = fabs(f->p - f->L);      /* pending alone is a cell */
    double e1 = fabs(f->p + dt - f->L); /* pending + this is a cell */
    int bit;

    if (e1 < e0) {
        f->L += (f->p + dt - f->L) * TRACK_RATE;
        f->pending = false;
        bit = 1;
    } else {
        f->L += (f->p - f->L) * TRACK_RATE;
        f->p = dt; /* this interval now waits for its own decision */
        bit = 0;
    }

    if (f->L < CELL_MIN * f->L0)
        f->L = CELL_MIN * f->L0;
    else if (f->L > CELL_MAX * f->L0)
        f->L = CELL_MAX * f->L0;
    return bit;
}

struct casdec
{
    double sr;
    casdec_block_cb cb;
    void* ctx;

    /* low-pass biquad */
    double lp_b0, lp_b1, lp_b2, lp_a1, lp_a2;
    double lp_x1, lp_x2, lp_y1, lp_y2;

    /* edge detector */
    uint64_t n;   /* sample counter */
    double prev;  /* previous filtered sample */
    double env;   /* peak envelope */
    double env_decay;
    int state;    /* Schmitt state: -1, 0 (unknown), +1 */
    double zc;    /* time of last zero crossing (samples) */
    bool have_zc;
    double last_edge;
    bool have_edge;

    struct fm fm;

    /* framing */
    uint64_t hunt; /* last 64 bits received, newest in bit 63 */
    bool in_block;
    unsigned nbits; /* bits collected into body */
    uint8_t body[CASDEC_BODY_LEN];
    double block_t0; /* time (samples) the body started */

    struct casdec_stats st;
};

static bool body_ok(const uint8_t* b)
{
    uint16_t sum = 0;
    for (int i = 0; i < 257; i++)
        sum += b[i];
    return b[256] == 0x03 && (b[257] | (b[258] << 8)) == sum;
}

/* --- framing -------------------------------------------------------- */

static void start_block(struct casdec* d, double t)
{
    d->in_block = true;
    d->st.syncs++;
    d->nbits = 0;
    memset(d->body, 0, sizeof d->body);
    d->block_t0 = t;
}

static void end_block(struct casdec* d, double t)
{
    struct casdec_block blk;

    memcpy(blk.body, d->body, sizeof blk.body);
    blk.ok = d->nbits == BODY_BITS && body_ok(blk.body);
    blk.t_start = d->block_t0 / d->sr;
    blk.t_end = t / d->sr;
    blk.bits = d->nbits;
    blk.baud = d->nbits / (blk.t_end - blk.t_start);

    d->in_block = false;
    d->hunt = 0;
    if (blk.ok)
        d->st.blocks_ok++;
    else
        d->st.blocks_bad++;
    if (d->cb)
        d->cb(d->ctx, &blk);
}

static void put_bit(struct casdec* d, int bit, double t)
{
    d->hunt = (d->hunt >> 1) | ((uint64_t)bit << 63);

    /*
     * Leadin + full sync (00 00 16 16 16 02) restarts framing even inside a
     * block: that means the current "block" came from a false sync.
     * Outside a block a shorter 16 16 02 is enough.
     */
    uint64_t full = d->hunt >> 16;               /* last 48 bits */
    uint32_t short3 = (uint32_t)(d->hunt >> 40); /* last 24 bits */

    if (full == 0x021616160000ull) {
        start_block(d, t);
        return;
    }
    if (!d->in_block) {
        if (short3 == 0x021616)
            start_block(d, t);
        return;
    }

    d->body[d->nbits >> 3] |= bit << (d->nbits & 7);
    if (++d->nbits == BODY_BITS)
        end_block(d, t);
}

static void reset_fm(struct casdec* d)
{
    d->fm.pending = false;
    d->fm.L = d->fm.L0;
    if (d->in_block && d->nbits > 0)
        end_block(d, d->last_edge); /* dropout mid-block: report as failed */
    d->in_block = false;
    d->hunt = 0;
}

static void interval(struct casdec* d, double dt, double t)
{
    if (dt > GAP_CELLS * d->fm.L) {
        if (d->fm.pending || d->hunt)
            d->st.gaps++;
        reset_fm(d);
        return;
    }
    int bit = fm_step(&d->fm, dt);
    if (bit >= 0) {
        d->st.bits++;
        put_bit(d, bit, t);
    }
}

/* --- public API ----------------------------------------------------- */

struct casdec* casdec_new(double sr, casdec_block_cb cb, void* ctx)
{
    struct casdec* d = calloc(1, sizeof *d);
    if (!d)
        return NULL;

    d->sr = sr;
    d->cb = cb;
    d->ctx = ctx;

    /* 2nd-order Butterworth low-pass at ~4 kHz (RBJ cookbook), for hiss */
    double f0 = fmin(4000.0, sr * 0.45);
    double w0 = 2.0 * M_PI * f0 / sr;
    double alpha = sin(w0) / (2.0 * M_SQRT1_2);
    double a0 = 1.0 + alpha;
    d->lp_b0 = (1.0 - cos(w0)) / 2.0 / a0;
    d->lp_b1 = (1.0 - cos(w0)) / a0;
    d->lp_b2 = d->lp_b0;
    d->lp_a1 = -2.0 * cos(w0) / a0;
    d->lp_a2 = (1.0 - alpha) / a0;

    d->env_decay = exp(-1.0 / (0.020 * sr)); /* 20 ms */

    d->fm.L0 = d->fm.L = sr / NOMINAL_BAUD;
    return d;
}

void casdec_free(struct casdec* d)
{
    free(d);
}

void casdec_feed(struct casdec* d, const float* s, size_t n)
{
    for (size_t i = 0; i < n; i++, d->n++) {
        double x = s[i];

        double z = d->lp_b0 * x + d->lp_b1 * d->lp_x1 + d->lp_b2 * d->lp_x2 -
                   d->lp_a1 * d->lp_y1 - d->lp_a2 * d->lp_y2;
        d->lp_x2 = d->lp_x1;
        d->lp_x1 = x;
        d->lp_y2 = d->lp_y1;
        d->lp_y1 = z;

        double a = fabs(z);
        d->env = a > d->env ? a : d->env * d->env_decay;

        /* zero crossing, interpolated */
        double t = (double)d->n;
        if ((d->prev < 0.0 && z >= 0.0) || (d->prev > 0.0 && z <= 0.0)) {
            d->zc = t - 1.0 + d->prev / (d->prev - z);
            d->have_zc = true;
        }
        d->prev = z;

        if (d->env < SILENCE)
            continue;

        /* Schmitt trigger: an edge is confirmed when the signal leaves the
           hysteresis band; it is timestamped at the preceding zero crossing */
        double h = HYSTERESIS * d->env;
        int ns = d->state;
        if (z > h && d->state <= 0)
            ns = 1;
        else if (z < -h && d->state >= 0)
            ns = -1;

        if (ns != d->state) {
            if (d->state != 0 && d->have_zc) {
                double et = d->zc;
                d->st.edges++;
                if (d->have_edge)
                    interval(d, et - d->last_edge, et);
                d->last_edge = et;
                d->have_edge = true;
            }
            d->state = ns;
            d->have_zc = false;
        }
    }
}

void casdec_get_stats(const struct casdec* d, struct casdec_stats* st)
{
    *st = d->st;
    st->samples = d->n;
    st->cell = d->fm.L;
    st->cell0 = d->fm.L0;
}

void casdec_finish(struct casdec* d)
{
    reset_fm(d);
}

/* --- filenames ------------------------------------------------------ */

static const char* abc_char(uint8_t c, char* buf)
{
    switch (c) {
    case 0x40: case 0x60: return "é";
    case 0x5b: case 0x7b: return "ä";
    case 0x5c: case 0x7c: return "ö";
    case 0x5d: case 0x7d: return "å";
    case 0x5e: case 0x7e: return "ü";
    case 0x7f: return "ÿ";
    case 0x24: return "¤";
    default:
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if (c < 0x20 || c > 0x7e || c == '/')
            c = '_';
        buf[0] = c;
        buf[1] = 0;
        return buf;
    }
}

void casdec_filename(char* dst, const uint8_t* src)
{
    char tmp[2];
    *dst = 0;
    for (int i = 0; i < 8; i++)
        if (src[i] != ' ')
            strcat(dst, abc_char(src[i], tmp));
    if (memcmp(src + 8, "   ", 3) && memcmp(src + 8, "Ufd", 3)) {
        strcat(dst, ".");
        for (int i = 8; i < 11; i++)
            if (src[i] != ' ')
                strcat(dst, abc_char(src[i], tmp));
    }
}
