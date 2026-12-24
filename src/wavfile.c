/*
 * wavfile.c - minimal WAV reader delivering mono float samples
 */
#include "wavfile.h"

#include <stdlib.h>
#include <string.h>

#define CHUNK_FRAMES 4096

static uint32_t le32(const uint8_t* p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t le16(const uint8_t* p)
{
    return p[0] | p[1] << 8;
}

struct wavfile* wav_open(const char* path, char* err, size_t errlen)
{
    uint8_t hdr[12];
    unsigned fmt = 0, nch = 0, bits = 0, sr = 0;
    uint32_t datalen = 0;
    FILE* f = fopen(path, "rb");

    if (!f) {
        snprintf(err, errlen, "%s: cannot open", path);
        return NULL;
    }
    if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) ||
        memcmp(hdr + 8, "WAVE", 4)) {
        snprintf(err, errlen, "%s: not a WAV file", path);
        goto fail;
    }

    for (;;) {
        uint8_t ch[8];
        if (fread(ch, 1, 8, f) != 8) {
            snprintf(err, errlen, "%s: no audio data", path);
            goto fail;
        }
        uint32_t len = le32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            uint8_t b[40] = {0};
            if (len > sizeof b || fread(b, 1, len, f) != len) {
                snprintf(err, errlen, "%s: bad format chunk", path);
                goto fail;
            }
            fmt = le16(b);
            nch = le16(b + 2);
            sr = le32(b + 4);
            bits = le16(b + 14);
            if (fmt == 0xfffe && len >= 26)
                fmt = le16(b + 24); /* WAVE_FORMAT_EXTENSIBLE subformat */
            if (len & 1)
                fgetc(f);
        } else if (!memcmp(ch, "data", 4)) {
            datalen = len;
            break;
        } else if (fseek(f, len + (len & 1), SEEK_CUR)) {
            snprintf(err, errlen, "%s: truncated", path);
            goto fail;
        }
    }

    if (!((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) ||
          (fmt == 3 && (bits == 32 || bits == 64))) ||
        !nch || !sr) {
        snprintf(err, errlen, "%s: unsupported WAV format (%u, %u bits)", path, fmt, bits);
        goto fail;
    }

    struct wavfile* w = calloc(1, sizeof *w);
    if (!w)
        goto fail;
    w->f = f;
    w->rate = sr;
    w->channels = nch;
    w->bits = bits;
    w->format = fmt;
    w->frame = bits / 8 * nch;
    w->left = datalen;
    w->seconds = (double)datalen / w->frame / sr;
    w->raw = malloc((size_t)CHUNK_FRAMES * w->frame);
    if (!w->raw) {
        free(w);
        goto fail;
    }
    return w;

fail:
    fclose(f);
    return NULL;
}

static double sample(const struct wavfile* w, const uint8_t* p)
{
    if (w->format == 3 && w->bits == 32) {
        float v;
        memcpy(&v, p, 4);
        return v;
    } else if (w->format == 3) {
        double v;
        memcpy(&v, p, 8);
        return v;
    }
    switch (w->bits) {
    case 8:
        return (p[0] - 128) / 128.0;
    case 16:
        return (int16_t)le16(p) / 32768.0;
    case 24:
        return ((int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 |
                          (uint32_t)p[2] << 24) >> 8) / 8388608.0;
    default:
        return (int32_t)le32(p) / 2147483648.0;
    }
}

size_t wav_read(struct wavfile* w, float* out, size_t max, int channel)
{
    size_t want = w->left / w->frame;
    unsigned bps = w->bits / 8;

    if (want > max)
        want = max;
    if (want > CHUNK_FRAMES)
        want = CHUNK_FRAMES;
    if (!want)
        return 0;

    size_t got = fread(w->raw, w->frame, want, w->f);
    w->left -= got * w->frame;
    if (got < want)
        w->left = 0; /* truncated file */

    for (size_t i = 0; i < got; i++) {
        const uint8_t* fr = w->raw + i * w->frame;
        if (channel >= 0 && (unsigned)channel < w->channels) {
            out[i] = (float)sample(w, fr + channel * bps);
        } else {
            double acc = 0;
            for (unsigned c = 0; c < w->channels; c++)
                acc += sample(w, fr + c * bps);
            out[i] = (float)(acc / w->channels);
        }
    }
    return got;
}

void wav_close(struct wavfile* w)
{
    if (!w)
        return;
    fclose(w->f);
    free(w->raw);
    free(w);
}
