/*
 * sound.c - ABC80 sound output (SN76477 on port 6) through SDL audio
 *
 * The chip itself is modelled in sn76477.c.  ABC80 music is made by
 * switching port 6 in a loop, so the exact moment of each write matters.
 * The CPU thread runs in bursts, so writes are stamped with the time their
 * TSTATE is due rather than the time they execute.  Each audio buffer then
 * covers the next stretch of that timeline, slightly behind real time, and
 * applies the writes at the matching positions.  The idea comes from
 * sound_timeline.h in abc80-pico
 * (github.com/andersrcarlsson-stack/abc80-pico-public, MIT).
 */
#include "sound.h"

#include "clock.h"
#include "nstime.h"
#include "sn76477.h"

#include <SDL.h>

#define SAMPLING_FREQ 44100
#define BUFFER_SAMPLES 1024
#define QUEUE_LEN 4096 /* port writes waiting to be played, at most */

/* A buffer ends this far behind real time, so its writes have been queued */
#define DELAY_NS INT64_C(20000000)
/* Further off than this (start, suspend, dropout): jump instead of trimming */
#define MAX_ERR_NS INT64_C(80000000)

struct event
{
    int64_t t; /* nstime() scale */
    uint8_t value;
};

static struct sn76477 chip;          /* audio thread only, after init */
static SDL_AudioDeviceID device_id;
static SDL_mutex* queue_lock;
static struct event queue[QUEUE_LEN];
static unsigned queue_n;
static bool running;                 /* device unpaused */
static int sample_rate;
static int64_t play_pos;             /* time where the next buffer starts */
static bool synced;                  /* play_pos is valid */

static void audio_callback(void* userdata, Uint8* stream, int length)
{
    static struct event ev[QUEUE_LEN];
    float* out = (float*)stream;
    const size_t n = (size_t)length / sizeof(float);
    const size_t steps = n * SN76477_OVERSAMPLE;
    const int64_t nominal = (int64_t)n * INT64_C(1000000000) / sample_rate;
    int64_t err = (int64_t)nstime() - DELAY_NS - (play_pos + nominal);
    unsigned nev = 0;
    size_t done = 0;
    (void)userdata;

    if (!synced || err > MAX_ERR_NS || err < -MAX_ERR_NS) {
        play_pos += err;
        err = 0;
        synced = true;
    }
    /* Follow the clock slowly (inaudibly), ignoring callback jitter */
    const int64_t span = nominal + err / 256;

    /* Take the writes due in this buffer, leave later ones queued */
    SDL_LockMutex(queue_lock);
    while (nev < queue_n && queue[nev].t < play_pos + span)
        nev++;
    SDL_memcpy(ev, queue, nev * sizeof ev[0]);
    queue_n -= nev;
    SDL_memmove(queue, queue + nev, queue_n * sizeof queue[0]);
    SDL_UnlockMutex(queue_lock);

    for (unsigned i = 0; i < nev; i++) {
        const int64_t dt = ev[i].t - play_pos;
        const size_t at = dt <= 0 ? 0 : (size_t)((double)dt / (double)span * (double)steps);
        if (at > done) {
            out += sn76477_run(&chip, out, at - done);
            done = at;
        }
        sn76477_write(&chip, ev[i].value);
    }
    sn76477_run(&chip, out, steps - done);
    play_pos += span;
}

void sound_event(uint8_t data)
{
    if (!device_id)
        return;
    const int64_t t = (int64_t)timer_tstate_time();

    SDL_LockMutex(queue_lock);
    if (queue_n < QUEUE_LEN)
        queue[queue_n++] = (struct event){t, data};
    else
        queue[QUEUE_LEN - 1].value = data; /* at least end up right */
    SDL_UnlockMutex(queue_lock);

    /* The device runs from the first write on, so tails can decay. */
    if (!running) {
        running = true;
        SDL_PauseAudioDevice(device_id, 0);
    }
}

void sound_init()
{
    SDL_AudioSpec want, have;

    if (SDL_InitSubSystem(SDL_INIT_AUDIO))
        return;

    SDL_zero(want);
    want.freq = SAMPLING_FREQ;
    want.format = AUDIO_F32SYS;
    want.channels = 1;
    want.samples = BUFFER_SAMPLES;
    want.callback = audio_callback;

    device_id = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!device_id)
        return;
    sample_rate = have.freq;
    synced = false;
    sn76477_init(&chip, sample_rate);
    queue_lock = SDL_CreateMutex();
    /* stays paused until the first OUT 6 */
}

void sound_destroy()
{
    if (device_id)
        SDL_CloseAudioDevice(device_id);
    device_id = 0;
    running = false;
    if (queue_lock)
        SDL_DestroyMutex(queue_lock);
    queue_lock = NULL;
}
