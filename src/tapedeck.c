/*
 * tapedeck.c - load cassette tapes from audio into the CAS: directory
 *
 * Audio input arrives on SDL's audio thread and is decoded right there
 * (the decoder runs ~1000x faster than real time).  Files are written by
 * castape, which keeps its state for the whole session, so playing a tape
 * again fills holes left by an earlier pass.  Status for the window title
 * is handed to the main thread under a mutex.
 */
#include "tapedeck.h"

#include "abcio.h" /* cas_path */
#include "casdecode.h"
#include "castape.h"
#include "screen.h"
#include "wavfile.h"

#include <SDL.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define STATUS_MS 200 /* how often the title is refreshed while listening */
#define DIAG_MS 2000  /* how often a diagnostic line is printed while listening */

static struct castape* tape;     /* session-wide file assembly */
static struct casdec* dec;       /* decoder for the current input */
static SDL_AudioDeviceID dev;    /* 0 when not listening */
static int dev_channels;

/* Live state, written from the audio thread */
static char cur_file[64];        /* file being received, "" if none */
static int cur_blocks;
static unsigned cur_bad;
static char last_event[128];     /* e.g. "gaol.bac done, 13 blocks" */
static float peak;               /* input peak since last status */
static bool from_wav;            /* decoding --tape: print tape timestamps */
static Uint32 last_status;

/* Diagnostics, written from the audio thread; read with the device locked */
static Uint64 diag_callbacks, diag_frames; /* since listening started */
static float diag_peak;                    /* since the last diagnostic line */
static double diag_sumsq;
static Uint64 diag_n;
static float diag_max_peak;                /* since listening started */
static Uint32 listen_start, last_diag, last_sync;
static struct casdec_stats diag_prev;      /* decoder counters at the last line */

/* Optional recording of what we hear (--taperecdir) */
const char* taperec_path;
static FILE* rec;
static char rec_name[1024];
static Uint32 rec_frames;
static int rec_rate;

/* Handed to the main thread */
static SDL_mutex* status_lock;
static char status[256];
static bool status_restore;      /* put the original title back */
static unsigned status_version, status_shown;

static void set_status(const char* s, bool restore)
{
    if (!status_lock)
        status_lock = SDL_CreateMutex();
    SDL_LockMutex(status_lock);
    snprintf(status, sizeof status, "%s", s);
    status_restore = restore;
    status_version++;
    SDL_UnlockMutex(status_lock);
}

static void fmt_time(char* buf, size_t len, double t)
{
    snprintf(buf, len, "%2d:%05.2f", (int)(t / 60), t - 60 * (int)(t / 60));
}

/* --- castape / decoder callbacks (audio thread, or main thread for WAV) */

static void on_report(void* ctx, const struct castape_report* r)
{
    bool wav = from_wav;
    char ts[16];
    (void)ctx;

    switch (r->what) {
    case CT_BLOCK:
        snprintf(cur_file, sizeof cur_file, "%s", r->file ? r->file : "");
        cur_blocks = r->blocks;
        cur_bad = r->bad;
        if (!r->blk->ok && !r->file)
            snprintf(last_event, sizeof last_event, "unreadable block");
        else
            last_event[0] = '\0';
        if (!wav) {
            const struct casdec_block* b = r->blk;
            if (b->ok)
                printf("TAPE:   %s block %u%s ok (%.0f baud)\n",
                       casdec_blktype(b) == 0xff ? "name" : "data", casdec_blkno(b),
                       r->file ? "" : " (no file name seen yet)", b->baud);
            else
                printf("TAPE:   bad block: %u of %d bits%s\n", b->bits,
                       8 * CASDEC_BODY_LEN,
                       b->bits < 8 * CASDEC_BODY_LEN ? " (signal dropped out)"
                                                     : " (checksum error)");
            fflush(stdout);
        }
        break;

    case CT_FILE_DONE:
        fmt_time(ts, sizeof ts, r->t);
        printf("TAPE: %s%s%-16s %s%s\n", wav ? ts : "", wav ? "  " : "",
               r->file ? r->file : "?", r->detail,
               r->merged ? "  [merged with earlier pass]" : "");
        fflush(stdout);
        snprintf(last_event, sizeof last_event, "%s %s", r->file ? r->file : "?",
                 r->partial ? "PARTIAL" : "done");
        cur_file[0] = '\0';
        break;

    case CT_LEFTOVER:
        fmt_time(ts, sizeof ts, r->t);
        printf("TAPE: %s%s(leftover) %s\n", wav ? ts : "", wav ? "  " : "", r->detail);
        fflush(stdout);
        break;
    }
}

static void on_block(void* ctx, const struct casdec_block* b)
{
    (void)ctx;
    castape_block(tape, b);
}

static bool ensure_tape(void)
{
    if (!tape)
        tape = castape_new(cas_path, false, on_report, NULL);
    return tape != NULL;
}

/* --- recording (16-bit mono WAV) ---------------------------------------- */

static void put_le(FILE* f, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        putc((v >> (8 * i)) & 0xff, f);
}

static void wav_header(FILE* f, int rate, uint32_t frames)
{
    uint32_t data = frames * 2;
    fputs("RIFF", f);
    put_le(f, 36 + data, 4);
    fputs("WAVEfmt ", f);
    put_le(f, 16, 4);
    put_le(f, 1, 2); /* PCM */
    put_le(f, 1, 2); /* mono */
    put_le(f, rate, 4);
    put_le(f, rate * 2, 4);
    put_le(f, 2, 2);
    put_le(f, 16, 2);
    fputs("data", f);
    put_le(f, data, 4);
}

static void rec_open(int rate)
{
    const char* dir = taperec_path;
    if (!dir || !dir[0])
        return;
    mkdir(dir, 0777);
    for (unsigned n = 1; n <= 9999; n++) {
        snprintf(rec_name, sizeof rec_name, "%s/tape%04u.wav", dir, n);
        rec = fopen(rec_name, "wbx");
        if (rec || errno != EEXIST)
            break;
    }
    if (!rec) {
        fprintf(stderr, "TAPE: cannot create a recording in %s: %s\n", dir,
                strerror(errno));
        return;
    }
    rec_rate = rate;
    rec_frames = 0;
    wav_header(rec, rate, 0);
    printf("TAPE: recording what is heard to %s\n", rec_name);
}

static void rec_write(const float* s, int n)
{
    for (int i = 0; i < n; i++) {
        float x = s[i] * 32767.0f;
        int v = x > 32767.0f ? 32767 : x < -32768.0f ? -32768 : (int)lrintf(x);
        put_le(rec, (uint16_t)v, 2);
    }
    rec_frames += n;
}

static void rec_close(void)
{
    if (!rec)
        return;
    fseek(rec, 0, SEEK_SET);
    wav_header(rec, rec_rate, rec_frames);
    fclose(rec);
    rec = NULL;
    printf("TAPE: saved %.1f s of audio in %s\n", (double)rec_frames / rec_rate,
           rec_name);
}

/* --- live input --------------------------------------------------------- */

static void update_status(void)
{
    char buf[256];
    int level = (int)(peak * 100.0f + 0.5f);
    const char* hint = level >= 99 ? " (clipping)" : level < 3 ? " (no signal?)" : "";

    if (cur_file[0])
        snprintf(buf, sizeof buf, "TAPE \xe2\x97\x8f %s block %d%s - level %d%%%s",
                 cur_file, cur_blocks > 0 ? cur_blocks - 1 : 0,
                 cur_bad ? ", errors" : "", level, hint);
    else if (last_event[0])
        snprintf(buf, sizeof buf, "TAPE \xe2\x97\x8f %s - level %d%%%s", last_event, level,
                 hint);
    else
        snprintf(buf, sizeof buf, "TAPE \xe2\x97\x8f listening - level %d%%%s", level, hint);
    set_status(buf, false);
    peak = 0.0f;
}

static void SDLCALL audio_in(void* userdata, Uint8* stream, int len)
{
    static float mono[8192];
    const float* in = (const float*)stream;
    int frames = len / (int)(sizeof(float) * dev_channels);
    (void)userdata;

    diag_callbacks++;
    diag_frames += frames;

    while (frames > 0) {
        int n = frames < 8192 ? frames : 8192;
        for (int i = 0; i < n; i++) {
            float acc = 0.0f;
            for (int c = 0; c < dev_channels; c++)
                acc += in[i * dev_channels + c];
            mono[i] = acc / dev_channels;
            float a = mono[i] < 0 ? -mono[i] : mono[i];
            if (a > peak)
                peak = a > 1.0f ? 1.0f : a;
            if (a > diag_peak)
                diag_peak = a;
            diag_sumsq += (double)mono[i] * mono[i];
        }
        diag_n += n;
        if (rec)
            rec_write(mono, n);
        casdec_feed(dec, mono, n);
        in += n * dev_channels;
        frames -= n;
    }

    Uint32 now = SDL_GetTicks();
    if (now - last_status >= STATUS_MS) {
        last_status = now;
        update_status();
    }
}

/* Main thread: print what the input and the decoder have been doing. */
static void print_diag(bool final)
{
    Uint64 callbacks, frames, n;
    float pk, maxpk;
    double sumsq;
    struct casdec_stats st;
    Uint32 now = SDL_GetTicks();
    double secs = (now - listen_start) / 1000.0;
    double dt = (now - last_diag) / 1000.0;

    SDL_LockAudioDevice(dev);
    callbacks = diag_callbacks;
    frames = diag_frames;
    pk = diag_peak;
    sumsq = diag_sumsq;
    n = diag_n;
    if (pk > diag_max_peak)
        diag_max_peak = pk;
    maxpk = diag_max_peak;
    casdec_get_stats(dec, &st);
    diag_peak = 0.0f;
    diag_sumsq = 0.0;
    diag_n = 0;
    SDL_UnlockAudioDevice(dev);

    last_diag = now;
    if (dt <= 0.0)
        dt = 1.0;

    if (final) {
        printf("TAPE: listened %.1f s: %llu samples in %llu callbacks, max level %.1f%%,"
               " %llu edges, %llu bits, %u syncs, %u good / %u bad blocks\n",
               secs, (unsigned long long)frames, (unsigned long long)callbacks,
               maxpk * 100.0, (unsigned long long)st.edges,
               (unsigned long long)st.bits, st.syncs, st.blocks_ok, st.blocks_bad);
        fflush(stdout);
        return;
    }

    double rms = n ? sqrt(sumsq / n) : 0.0;
    double edges = (st.edges - diag_prev.edges) / dt;
    double bits = (st.bits - diag_prev.bits) / dt;
    unsigned syncs = st.syncs - diag_prev.syncs;
    unsigned gaps = st.gaps - diag_prev.gaps;

    if (syncs)
        last_sync = now;

    printf("TAPE: %3.0fs  %6.0f samples/s  level peak %5.1f%% rms %5.2f%%"
           "  edges/s %5.0f  bits/s %4.0f  speed %3.0f%%  syncs +%u  gaps +%u"
           "  blocks %u ok %u bad\n",
           secs, n / dt, pk * 100.0, rms * 100.0, edges, bits,
           st.cell > 0 ? 100.0 * st.cell0 / st.cell : 0.0, syncs, gaps, st.blocks_ok,
           st.blocks_bad);

    /* Say what the numbers most likely mean */
    if (callbacks == 0)
        printf("TAPE:   ! no audio is arriving from the input device at all\n");
    else if (n == 0)
        printf("TAPE:   ! audio input has stalled (no samples in the last %.0f s)\n", dt);
    else if (pk == 0.0f)
        printf("TAPE:   ! the input is pure digital silence - on macOS, check that the"
               " terminal app may use the microphone (System Settings > Privacy &"
               " Security > Microphone), and the input device/volume in Sound"
               " settings\n");
    else if (pk < 0.01f)
        printf("TAPE:   ! the input is nearly silent - is the tape playing and the"
               " volume up?\n");
    else if (pk >= 0.99f)
        printf("TAPE:   ! the input is clipping - turn the volume down\n");
    else if (st.cell0 > 0 && (st.cell <= 0.81 * st.cell0 || st.cell >= 1.24 * st.cell0))
        printf("TAPE:   (sound, but the bit timing does not lock - a clean tape signal"
               " holds speed near 100%%; the signal may be distorted or too noisy)\n");
    else if (now - last_sync >= 6000)
        printf("TAPE:   (sound, but no cassette block start found in the last %.0f s;"
               " a tape gives ~730 bits/s and 730-1460 edges/s)\n",
               (now - last_sync) / 1000.0);
    fflush(stdout);
    diag_prev = st;
}

static void start_listening(void)
{
    SDL_AudioSpec want, have;

    if (!ensure_tape())
        return;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        fprintf(stderr, "TAPE: no audio: %s\n", SDL_GetError());
        return;
    }

    int ndev = SDL_GetNumAudioDevices(1);
    printf("TAPE: audio driver %s, %d input device%s:\n", SDL_GetCurrentAudioDriver(),
           ndev, ndev == 1 ? "" : "s");
    for (int i = 0; i < ndev; i++)
        printf("TAPE:   %d: %s\n", i, SDL_GetAudioDeviceName(i, 1));
#if SDL_VERSION_ATLEAST(2, 24, 0)
    {
        char* name = NULL;
        SDL_AudioSpec spec;
        if (!SDL_GetDefaultAudioInfo(&name, &spec, 1) && name) {
            printf("TAPE: default input: %s (%d Hz, %d channel%s)\n", name, spec.freq,
                   spec.channels, spec.channels == 1 ? "" : "s");
            SDL_free(name);
        }
    }
#endif

    memset(&want, 0, sizeof want);
    want.freq = 48000;
    want.format = AUDIO_F32SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audio_in;

    dev = SDL_OpenAudioDevice(NULL, 1, &want, &have,
                              SDL_AUDIO_ALLOW_FREQUENCY_CHANGE |
                                  SDL_AUDIO_ALLOW_CHANNELS_CHANGE);
    if (!dev) {
        fprintf(stderr, "TAPE: cannot open audio input: %s\n", SDL_GetError());
        set_status("TAPE: no audio input available", false);
        return;
    }
    dev_channels = have.channels;
    dec = casdec_new(have.freq, on_block, NULL);
    cur_file[0] = last_event[0] = '\0';
    peak = 0.0f;
    last_status = SDL_GetTicks();
    diag_callbacks = diag_frames = diag_n = 0;
    diag_peak = diag_max_peak = 0.0f;
    diag_sumsq = 0.0;
    memset(&diag_prev, 0, sizeof diag_prev);
    listen_start = last_diag = last_sync = last_status;
    rec_open(have.freq);

    printf("TAPE: listening on the default audio input (%d Hz, %d channel%s,"
           " %d-sample buffers) - files go to %s/; Alt-t to stop\n",
           have.freq, have.channels, have.channels == 1 ? "" : "s", have.samples,
           cas_path);
    printf("TAPE: a status line follows every %d s; the window title shows the"
           " level\n",
           DIAG_MS / 1000);
    fflush(stdout);
    update_status();
    SDL_PauseAudioDevice(dev, 0);
}

static void stop_listening(void)
{
    if (!dev)
        return;
    print_diag(true);
    SDL_CloseAudioDevice(dev); /* waits for the callback to finish */
    dev = 0;
    rec_close();
    casdec_finish(dec);        /* a block cut off mid-way */
    casdec_free(dec);
    dec = NULL;
    castape_end(tape);         /* finish the current file */
    printf("TAPE: stopped listening\n");
    fflush(stdout);
    set_status("", true);
}

/* --- public API ------------------------------------------------------- */

void tapedeck_toggle(void)
{
    if (dev)
        stop_listening();
    else
        start_listening();
}

void tapedeck_poll(void)
{
    char buf[256];
    bool restore;

    if (dev && SDL_GetTicks() - last_diag >= DIAG_MS)
        print_diag(false);

    if (!status_lock)
        return;
    SDL_LockMutex(status_lock);
    if (status_version == status_shown) {
        SDL_UnlockMutex(status_lock);
        return;
    }
    status_shown = status_version;
    snprintf(buf, sizeof buf, "%s", status);
    restore = status_restore;
    SDL_UnlockMutex(status_lock);

    screen_set_title(restore ? NULL : buf);
}

void tapedeck_shutdown(void)
{
    stop_listening();
    castape_free(tape);
    tape = NULL;
}

bool tapedeck_load_wav(const char* path)
{
    char err[256];
    struct wavfile* w;

    if (!ensure_tape())
        return false;
    w = wav_open(path, err, sizeof err);
    if (!w) {
        fprintf(stderr, "TAPE: %s\n", err);
        return false;
    }
    printf("TAPE: decoding %s (%d:%02d) into %s/\n", path, (int)w->seconds / 60,
           (int)w->seconds % 60, cas_path);

    from_wav = true;
    struct casdec* d = casdec_new(w->rate, on_block, NULL);
    float buf[4096];
    size_t n;
    while ((n = wav_read(w, buf, 4096, -1)) > 0)
        casdec_feed(d, buf, n);
    casdec_finish(d);
    casdec_free(d);
    castape_end(tape);
    from_wav = false;
    wav_close(w);
    return true;
}
