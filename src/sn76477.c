/*
 * sn76477.c - TI SN76477 complex sound generator, as wired in the ABC80
 *
 * Datasheet: https://www.experimentalistsanonymous.com/diy/Datasheets/SN76477.pdf
 * Circuit:   https://www.abc80.net/archive/luxor/ABC80/Mikrodatorns-ABC.pdf
 *
 * Port 6 is a latch driving the chip's logic inputs:
 *
 *   bit  pin  function
 *    0    9   system inhibit, inverted: 1 = sound on
 *    1   16   external VCO voltage via 1.5k/1k divider: 0 = 0 V, 1 = ~2 V
 *    2   22   VCO select: 1 = the SLF triangle sweeps the VCO
 *    3   25   mixer select B
 *    4   26   mixer select A
 *    5   27   mixer select C
 *    6   28   envelope select 2
 *    7    1   envelope select 1
 *
 * Mixer (C B A): 000 VCO, 001 SLF, 010 noise, 011 VCO/noise, 100 SLF/noise,
 * 101 SLF/VCO/noise, 110 SLF/VCO, 111 inhibit.  The mixer is digital: a
 * combination is the AND of the square-wave signals (e.g. SLF/VCO beeps the
 * tone on and off at the SLF rate).
 *
 * Envelope (pin 1, pin 28): 00 follows the VCO, 01 mixer only (constant),
 * 10 one-shot, 11 follows every other VCO cycle.  The envelope charges the
 * attack/decay capacitor while high and discharges it while low; the
 * capacitor sets the output amplitude.
 *
 * Component values on the ABC80 board and what they give (datasheet
 * equations, which are approximate):
 *   SLF       220k, 1u     0.64/RC          = 2.9 Hz
 *   VCO       100k, 10n    0.64/RC          = 640 Hz minimum, 10x range
 *   noise     330k, 390p   1.28/RC          = 9.9 kHz low-pass
 *   one-shot  330k, 0.1u   0.8*RC           = 26 ms
 *   attack    2.2k, 10u    RC               = 22 ms
 *   decay     47k,  10u    RC               = 470 ms
 *
 * Not on the schematic table, so guessed: pitch control (pin 19) is taken as
 * high (50% VCO duty cycle), the noise clock (47k) as about 25 kHz, and the
 * latch high level as 5 V.  A recording of a real ABC80 can settle these.
 *
 * Everything runs OVERSAMPLE times faster than the output and is averaged
 * down, so square waves up to 6.4 kHz don't alias badly.
 */
#include "sn76477.h"

#include <math.h>

#define OVERSAMPLE SN76477_OVERSAMPLE

#define SLF_HZ (0.64 / (220e3 * 1e-6))
#define SLF_VMIN 0.33 /* SLF triangle swing (typical values for this chip) */
#define SLF_VMAX 2.37

#define VCO_FMIN (0.64 / (100e3 * 10e-9))
#define VCO_VSAT 2.35 /* external VCO voltage giving the minimum frequency */
#define VCO_V0 (VCO_VSAT / 9.0) /* makes 0 V give 10x the minimum frequency */
#define VCO_EXT_HIGH (5.0 * 1.0 / (1.5 + 1.0)) /* bit 1 through the divider */
#define VCO_DUTY 0.5

#define NOISE_CLOCK_HZ 25000.0
#define NOISE_CUTOFF_HZ (1.28 / (330e3 * 390e-12))

#define ONESHOT_S (0.8 * 330e3 * 0.1e-6)
#define ATTACK_S (2.2e3 * 10e-6)
#define DECAY_S (47e3 * 10e-6)

#define OUT_GAIN 0.3f      /* full-amplitude square -> +-0.15 */
#define DC_BLOCK_HZ 20.0   /* coupling capacitor to the amplifier */

/*
 * Releasing system inhibit produces an audible click on real hardware even
 * when the mixer is inhibited and no tone is generated - the analog
 * transient of the chip switching on.
 */
#define CLICK_S 0.005f
#define CLICK_AMPLITUDE (OUT_GAIN * 1.5f)

#define PI 3.14159265358979323846

void sn76477_init(struct sn76477* c, int sample_rate)
{
    *c = (struct sn76477){0};
    c->rate = (float)sample_rate;
    c->dt = 1.0 / ((double)sample_rate * OVERSAMPLE);
    c->lfsr = 1;
    c->nf_coef = (float)(1.0 - exp(-2.0 * PI * NOISE_CUTOFF_HZ * c->dt));
    c->hp_coef = (float)exp(-2.0 * PI * DC_BLOCK_HZ / sample_rate);
    c->click_pos = (size_t)-1;
}

void sn76477_write(struct sn76477* c, uint8_t value)
{
    if (!(c->reg & 1) && (value & 1)) {
        /* system inhibit high -> low: starts the one-shot, clicks */
        c->oneshot_left = ONESHOT_S;
        c->click_pos = 0;
    }
    /*
     * Restart the VCO when its pitch or the mixer changes.  ABC80 music is
     * made by switching port 6 in a loop, with pulses that may be shorter
     * than a VCO cycle; with a free-running VCO every pulse comes out
     * different, which sounds like static.  A simplification taken from
     * abc80-pico (github.com/andersrcarlsson-stack/abc80-pico-public, MIT).
     */
    if ((c->reg ^ value) & 0x3e) {
        c->vco_phase = 0.0;
        c->vco_out = 1;
    }
    c->reg = value;
}

/* One internal step; returns the amplitude-modulated output, 0..1 */
static float step(struct sn76477* c)
{
    const uint8_t r = c->reg;
    const int enabled = r & 1;
    const double dt = c->dt;

    /* Super-low-frequency oscillator: triangle, square out while falling,
       as in MAME and in H. Peter Anvin's abcsound.c */
    c->slf_phase += SLF_HZ * dt;
    if (c->slf_phase >= 1.0)
        c->slf_phase -= 1.0;
    const int rising = c->slf_phase < 0.5;
    const int slf_out = !rising;
    const double slf_v = rising ? SLF_VMIN + (SLF_VMAX - SLF_VMIN) * 2.0 * c->slf_phase
                                : SLF_VMAX - (SLF_VMAX - SLF_VMIN) * 2.0 * (c->slf_phase - 0.5);

    /* VCO: higher control voltage, lower frequency */
    double v = (r & 4) ? slf_v : (r & 2) ? VCO_EXT_HIGH : 0.0;
    if (v > VCO_VSAT)
        v = VCO_VSAT;
    c->vco_phase += VCO_FMIN * (VCO_VSAT + VCO_V0) / (v + VCO_V0) * dt;
    if (c->vco_phase >= 1.0)
        c->vco_phase -= 1.0;
    const int vco = c->vco_phase < VCO_DUTY;
    if (vco && !c->vco_out)
        c->alt ^= 1;
    c->vco_out = vco;

    /* Noise: pseudo-random bits, low-pass filtered, back to logic level */
    c->noise_phase += NOISE_CLOCK_HZ * dt;
    while (c->noise_phase >= 1.0) {
        uint32_t bit = (c->lfsr ^ (c->lfsr >> 3)) & 1; /* x^17 + x^14 + 1 */
        c->lfsr = (c->lfsr >> 1) | (bit << 16);
        c->noise_phase -= 1.0;
    }
    c->noise_filt += ((float)(c->lfsr & 1) - c->noise_filt) * c->nf_coef;
    const int noise = c->noise_filt > 0.5f;

    /* Mixer: C B A = bits 5 3 4 */
    int mix;
    switch ((r >> 3 & 4) | (r >> 2 & 2) | (r >> 4 & 1)) {
    case 0: mix = vco; break;
    case 1: mix = slf_out; break;
    case 2: mix = noise; break;
    case 3: mix = vco & noise; break;
    case 4: mix = slf_out & noise; break;
    case 5: mix = slf_out & vco & noise; break;
    case 6: mix = slf_out & vco; break;
    default: mix = 0; break;
    }

    /* Envelope: pin 1 = bit 7, pin 28 = bit 6 */
    int env;
    if (c->oneshot_left > 0.0)
        c->oneshot_left -= dt;
    switch (r >> 6) {
    case 0: env = vco; break;
    case 1: env = 1; break;
    case 2: env = c->oneshot_left > 0.0; break;
    default: env = vco & c->alt; break;
    }
    env &= enabled;

    /* Attack/decay capacitor */
    if (env) {
        c->ad += (float)(dt / ATTACK_S);
        if (c->ad > 1.0f)
            c->ad = 1.0f;
    } else {
        c->ad -= (float)(dt / DECAY_S);
        if (c->ad < 0.0f)
            c->ad = 0.0f;
    }

    return enabled && mix ? c->ad : 0.0f;
}

/* Output stage, once per sample */
static float finish(struct sn76477* c)
{
    const size_t click_len = (size_t)(CLICK_S * c->rate);
    const float click_tau = (float)click_len / 4.0f;
    const float x = c->acc * (1.0f / OVERSAMPLE);

    /* AC coupling: the chip output is unipolar */
    c->hp_y = c->hp_coef * (c->hp_y + x - c->hp_x);
    c->hp_x = x;
    float y = c->hp_y * OUT_GAIN;

    if (c->click_pos < click_len) {
        y += CLICK_AMPLITUDE * expf(-(float)c->click_pos / click_tau);
        c->click_pos++;
    }
    return y;
}

size_t sn76477_run(struct sn76477* c, float* out, size_t steps)
{
    size_t n = 0;

    while (steps--) {
        c->acc += step(c);
        if (++c->acc_n == OVERSAMPLE) {
            out[n++] = finish(c);
            c->acc = 0.0f;
            c->acc_n = 0;
        }
    }
    return n;
}

void sn76477_render(struct sn76477* c, float* out, size_t n)
{
    sn76477_run(c, out, n * OVERSAMPLE);
}
