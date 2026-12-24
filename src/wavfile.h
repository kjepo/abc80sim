/*
 * wavfile.h - minimal WAV reader (PCM 8/16/24/32-bit, float 32/64-bit,
 * WAVE_FORMAT_EXTENSIBLE, arbitrary extra chunks), delivering mono float.
 */
#ifndef WAVFILE_H
#define WAVFILE_H

#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct wavfile
{
    FILE* f;
    unsigned rate;     /* frames per second */
    unsigned channels;
    unsigned bits;     /* per sample */
    unsigned format;   /* 1 = PCM, 3 = IEEE float */
    double seconds;    /* duration */
    uint32_t left;     /* data bytes not yet read */
    unsigned frame;    /* bytes per frame */
    uint8_t* raw;
};

/* Returns NULL on failure, with a message in err. */
struct wavfile* wav_open(const char* path, char* err, size_t errlen);

/*
 * Read up to max frames as mono float in [-1, 1]: all channels mixed, or
 * only channel `channel` if it is >= 0.  Returns frames read, 0 at end.
 */
size_t wav_read(struct wavfile* w, float* out, size_t max, int channel);

void wav_close(struct wavfile* w);

#ifdef __cplusplus
}
#endif

#endif /* WAVFILE_H */
