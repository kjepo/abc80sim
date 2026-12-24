/*
 * sn76477.h - TI SN76477 complex sound generator, as wired in the ABC80
 *
 * Pure model, no SDL: feed it the bytes written to port 6 and pull
 * samples.  The caller decides when (in samples) each write takes effect.
 */
#ifndef SN76477_H
#define SN76477_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sn76477
{
    uint8_t reg;          /* last byte written to port 6 */
    double dt;            /* seconds per internal step */
    float rate;           /* output sample rate */

    double slf_phase;     /* 0..1, rising half first */
    double vco_phase;     /* 0..1 */
    int vco_out, alt;     /* VCO output, alternating-cycle flip-flop */
    uint32_t lfsr;        /* noise generator */
    double noise_phase;
    float noise_filt, nf_coef;
    double oneshot_left;  /* seconds left of the one-shot, <= 0 if idle */
    float ad;             /* attack/decay capacitor, 0..1 */
    float hp_x, hp_y, hp_coef; /* output coupling capacitor (DC block) */
    size_t click_pos;     /* samples into an enable click */
    float acc;            /* output sample being built */
    unsigned acc_n;       /* internal steps in it so far */
};

void sn76477_init(struct sn76477* c, int sample_rate);

/* A byte written to port 6 */
void sn76477_write(struct sn76477* c, uint8_t value);

/* Internal steps per output sample */
#define SN76477_OVERSAMPLE 8

/*
 * Run a number of internal steps, so that writes can land inside a sample.
 * Stores each sample completed and returns how many there were.
 */
size_t sn76477_run(struct sn76477* c, float* out, size_t steps);

/* Generate n mono samples, nominally within -1..1 */
void sn76477_render(struct sn76477* c, float* out, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* SN76477_H */
